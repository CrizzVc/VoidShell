#include "core/MediaMonitor.hpp"

#include <wincodec.h>
#include <wrl/client.h>

#pragma warning(push, 0)
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#pragma warning(pop)

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>

namespace voidshell {

namespace {

using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;
using winrt::Windows::Storage::Streams::DataReader;
using winrt::Windows::Storage::Streams::IRandomAccessStreamWithContentType;

bool DecodeImageBytesToBgra(
    const std::vector<std::uint8_t>& bytes,
    int& outW,
    int& outH,
    std::vector<std::uint8_t>& outBgra
) {
    outW = 0;
    outH = 0;
    outBgra.clear();
    if (bytes.empty()) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(::CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wic.GetAddressOf())))) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.GetAddressOf()))) {
        return false;
    }
    if (FAILED(stream->InitializeFromMemory(
            const_cast<BYTE*>(reinterpret_cast<const BYTE*>(bytes.data())),
            static_cast<DWORD>(bytes.size())))) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromStream(
            stream.Get(),
            nullptr,
            WICDecodeMetadataCacheOnLoad,
            decoder.GetAddressOf()))) {
        return false;
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) {
        return false;
    }

    UINT srcW = 0;
    UINT srcH = 0;
    if (FAILED(frame->GetSize(&srcW, &srcH)) || srcW == 0 || srcH == 0) {
        return false;
    }

    constexpr UINT kMaxDim = 256;
    UINT dstW = srcW;
    UINT dstH = srcH;
    if (srcW > kMaxDim || srcH > kMaxDim) {
        const double scale = static_cast<double>(kMaxDim) / static_cast<double>(std::max(srcW, srcH));
        dstW = std::max<UINT>(1, static_cast<UINT>(srcW * scale));
        dstH = std::max<UINT>(1, static_cast<UINT>(srcH * scale));
    }

    Microsoft::WRL::ComPtr<IWICBitmapSource> source = frame;
    if (dstW != srcW || dstH != srcH) {
        Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(scaler.GetAddressOf())) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), dstW, dstH, WICBitmapInterpolationModeFant))) {
            source = scaler;
        } else {
            dstW = srcW;
            dstH = srcH;
        }
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf()))) {
        return false;
    }
    if (FAILED(converter->Initialize(
            source.Get(),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return false;
    }

    const UINT stride = dstW * 4;
    const std::size_t totalBytes = static_cast<std::size_t>(stride) * dstH;
    if (totalBytes == 0 || totalBytes > 16ULL * 1024ULL * 1024ULL) {
        return false;
    }

    outBgra.resize(totalBytes);
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(outBgra.size()), outBgra.data()))) {
        outBgra.clear();
        return false;
    }

    outW = static_cast<int>(dstW);
    outH = static_cast<int>(dstH);
    return true;
}

void ExtractDominantColor(
    const std::vector<std::uint8_t>& bgra,
    int width,
    int height,
    std::uint8_t& red,
    std::uint8_t& green,
    std::uint8_t& blue
) {
    red = 18;
    green = 18;
    blue = 20;
    if (width <= 0 || height <= 0 || bgra.size() < static_cast<std::size_t>(width) * height * 4) {
        return;
    }

    constexpr int kBucketCount = 16;
    struct Bucket {
        std::uint64_t weight = 0;
        std::uint64_t red = 0;
        std::uint64_t green = 0;
        std::uint64_t blue = 0;
    };
    std::array<Bucket, kBucketCount * kBucketCount * kBucketCount> buckets{};

    for (int y = 0; y < height; y += 2) {
        for (int x = 0; x < width; x += 2) {
            const std::size_t i = (static_cast<std::size_t>(y) * width + x) * 4;
            const int b = bgra[i + 0];
            const int g = bgra[i + 1];
            const int r = bgra[i + 2];
            const int maxChannel = std::max({ r, g, b });
            const int minChannel = std::min({ r, g, b });
            const int saturation = maxChannel - minChannel;
            if (maxChannel < 18 || minChannel > 244) {
                continue;
            }

            const int rb = r / 32;
            const int gb = g / 32;
            const int bb = b / 32;
            const std::size_t bucket = (rb * kBucketCount + gb) * kBucketCount + bb;
            const std::uint64_t weight = 1 + static_cast<std::uint64_t>(saturation);
            buckets[bucket].weight += weight;
            buckets[bucket].red += static_cast<std::uint64_t>(r) * weight;
            buckets[bucket].green += static_cast<std::uint64_t>(g) * weight;
            buckets[bucket].blue += static_cast<std::uint64_t>(b) * weight;
        }
    }

    std::size_t best = 0;
    std::uint64_t bestWeight = 0;
    for (std::size_t i = 0; i < buckets.size(); ++i) {
        if (buckets[i].weight > bestWeight) {
            bestWeight = buckets[i].weight;
            best = i;
        }
    }
    if (bestWeight == 0) {
        return;
    }

    red = static_cast<std::uint8_t>(std::clamp<std::uint64_t>(buckets[best].red / buckets[best].weight, 0, 255));
    green = static_cast<std::uint8_t>(std::clamp<std::uint64_t>(buckets[best].green / buckets[best].weight, 0, 255));
    blue = static_cast<std::uint8_t>(std::clamp<std::uint64_t>(buckets[best].blue / buckets[best].weight, 0, 255));
}

// Fast 3-pass separable box blur on a tiny 64x64 copy (converges to smooth Gaussian blur, 0% runtime cost).
void BuildBlurredThumbnail(
    const std::vector<std::uint8_t>& srcBgra,
    int srcW,
    int srcH,
    int& outW,
    int& outH,
    std::vector<std::uint8_t>& outBgra
) {
    outW = 0;
    outH = 0;
    outBgra.clear();
    if (srcW <= 0 || srcH <= 0 || srcBgra.size() < static_cast<std::size_t>(srcW) * srcH * 4) {
        return;
    }

    constexpr int kBlurSize = 64;
    constexpr int kRadius = 6;
    std::vector<float> bufA(static_cast<std::size_t>(kBlurSize) * kBlurSize * 4, 0.0f);
    std::vector<float> bufB(bufA.size(), 0.0f);

    // Bilinear-ish downsample to 64x64 (keeping opaque alpha for clean card backdrop)
    for (int y = 0; y < kBlurSize; ++y) {
        const int sy = std::clamp((y * srcH) / kBlurSize, 0, srcH - 1);
        for (int x = 0; x < kBlurSize; ++x) {
            const int sx = std::clamp((x * srcW) / kBlurSize, 0, srcW - 1);
            const std::size_t si = (static_cast<std::size_t>(sy) * srcW + sx) * 4;
            const std::size_t di = (static_cast<std::size_t>(y) * kBlurSize + x) * 4;
            bufA[di + 0] = static_cast<float>(srcBgra[si + 0]);
            bufA[di + 1] = static_cast<float>(srcBgra[si + 1]);
            bufA[di + 2] = static_cast<float>(srcBgra[si + 2]);
            bufA[di + 3] = 255.0f;
        }
    }

    const float invWindow = 1.0f / static_cast<float>(kRadius * 2 + 1);
    for (int pass = 0; pass < 3; ++pass) {
        // Horizontal pass: A -> B
        for (int y = 0; y < kBlurSize; ++y) {
            for (int x = 0; x < kBlurSize; ++x) {
                float b = 0.0f, g = 0.0f, r = 0.0f;
                for (int k = -kRadius; k <= kRadius; ++k) {
                    const int kx = std::clamp(x + k, 0, kBlurSize - 1);
                    const std::size_t idx = (static_cast<std::size_t>(y) * kBlurSize + kx) * 4;
                    b += bufA[idx + 0];
                    g += bufA[idx + 1];
                    r += bufA[idx + 2];
                }
                const std::size_t di = (static_cast<std::size_t>(y) * kBlurSize + x) * 4;
                bufB[di + 0] = b * invWindow;
                bufB[di + 1] = g * invWindow;
                bufB[di + 2] = r * invWindow;
                bufB[di + 3] = 255.0f;
            }
        }
        // Vertical pass: B -> A
        for (int y = 0; y < kBlurSize; ++y) {
            for (int x = 0; x < kBlurSize; ++x) {
                float b = 0.0f, g = 0.0f, r = 0.0f;
                for (int k = -kRadius; k <= kRadius; ++k) {
                    const int ky = std::clamp(y + k, 0, kBlurSize - 1);
                    const std::size_t idx = (static_cast<std::size_t>(ky) * kBlurSize + x) * 4;
                    b += bufB[idx + 0];
                    g += bufB[idx + 1];
                    r += bufB[idx + 2];
                }
                const std::size_t di = (static_cast<std::size_t>(y) * kBlurSize + x) * 4;
                bufA[di + 0] = b * invWindow;
                bufA[di + 1] = g * invWindow;
                bufA[di + 2] = r * invWindow;
                bufA[di + 3] = 255.0f;
            }
        }
    }

    outBgra.resize(bufA.size());
    for (std::size_t i = 0; i < bufA.size(); ++i) {
        outBgra[i] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(bufA[i] + 0.5f), 0, 255));
    }
    outW = kBlurSize;
    outH = kBlurSize;
}

double TimeSpanToSeconds(winrt::Windows::Foundation::TimeSpan ts) noexcept {
    const double sec = static_cast<double>(ts.count()) / 10'000'000.0;
    return std::isfinite(sec) ? sec : 0.0;
}

GlobalSystemMediaTransportControlsSession PickBestSession(
    const GlobalSystemMediaTransportControlsSessionManager& mgr
) {
    try {
        auto current = mgr.GetCurrentSession();
        if (current) {
            auto info = current.GetPlaybackInfo();
            if (info && info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                return current;
            }
        }

        auto sessions = mgr.GetSessions();
        for (uint32_t i = 0; i < sessions.Size(); ++i) {
            auto s = sessions.GetAt(i);
            auto info = s.GetPlaybackInfo();
            if (info && info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                return s;
            }
        }

        return current ? current : (sessions.Size() > 0 ? sessions.GetAt(0) : GlobalSystemMediaTransportControlsSession{ nullptr });
    } catch (...) {
        return GlobalSystemMediaTransportControlsSession{ nullptr };
    }
}

std::vector<std::uint8_t> ReadThumbnailBytes(
    const winrt::Windows::Storage::Streams::IRandomAccessStreamReference& thumbRef
) {
    std::vector<std::uint8_t> bytes;
    if (!thumbRef) {
        return bytes;
    }
    try {
        IRandomAccessStreamWithContentType stream = thumbRef.OpenReadAsync().get();
        if (!stream) {
            return bytes;
        }
        const uint64_t size = stream.Size();
        if (size == 0 || size > 8ULL * 1024ULL * 1024ULL) {
            return bytes;
        }
        DataReader reader(stream.GetInputStreamAt(0));
        const uint32_t loaded = reader.LoadAsync(static_cast<uint32_t>(size)).get();
        if (loaded == 0 || loaded > size) {
            return bytes;
        }
        bytes.resize(loaded);
        reader.ReadBytes(bytes);
    } catch (...) {
        bytes.clear();
    }
    return bytes;
}

} // namespace

MediaMonitor::~MediaMonitor() {
    Stop();
}

void MediaMonitor::Start() {
    if (worker_.joinable()) {
        return;
    }
    stopRequested_.store(false);
    worker_ = std::thread([this]() { WorkerLoop(); });
}

void MediaMonitor::Stop() {
    stopRequested_.store(true);
    if (worker_.joinable()) {
        worker_.join();
    }
}

MediaSnapshot MediaMonitor::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

MediaSnapshot MediaMonitor::GetMetadataSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    MediaSnapshot copy{};
    copy.hasSession = snapshot_.hasSession;
    copy.isPlaying = snapshot_.isPlaying;
    copy.canSeek = snapshot_.canSeek;
    copy.title = snapshot_.title;
    copy.artist = snapshot_.artist;
    copy.album = snapshot_.album;
    copy.sourceAppId = snapshot_.sourceAppId;
    copy.positionSeconds = snapshot_.positionSeconds;
    copy.durationSeconds = snapshot_.durationSeconds;
    copy.snapshotTickMs = snapshot_.snapshotTickMs;
    copy.artVersion = snapshot_.artVersion;
    copy.artWidth = snapshot_.artWidth;
    copy.artHeight = snapshot_.artHeight;
    copy.artDominantRed = snapshot_.artDominantRed;
    copy.artDominantGreen = snapshot_.artDominantGreen;
    copy.artDominantBlue = snapshot_.artDominantBlue;
    copy.blurredWidth = snapshot_.blurredWidth;
    copy.blurredHeight = snapshot_.blurredHeight;
    return copy;
}

void MediaMonitor::EnqueueCommand(PendingCommand cmd) {
    std::lock_guard<std::mutex> lock(mutex_);
    commands_.push_back(cmd);
}

void MediaMonitor::TogglePlayPause() {
    EnqueueCommand({ CommandKind::PlayPause, 0.0 });
}

void MediaMonitor::PreviousTrack() {
    EnqueueCommand({ CommandKind::Prev, 0.0 });
}

void MediaMonitor::NextTrack() {
    EnqueueCommand({ CommandKind::Next, 0.0 });
}

void MediaMonitor::SeekToFraction(double fraction) {
    if (std::isfinite(fraction)) {
        EnqueueCommand({ CommandKind::Seek, std::clamp(fraction, 0.0, 1.0) });
    }
}

void MediaMonitor::WorkerLoop() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
        // Already initialized on this thread; continue safely.
    }

    GlobalSystemMediaTransportControlsSessionManager manager{ nullptr };
    std::wstring lastTrackKey;
    std::uint64_t nextArtVersion = 1;
    std::uint64_t currentArtVersion = 0;
    int cachedArtW = 0;
    int cachedArtH = 0;
    std::uint8_t cachedDominantRed = 18;
    std::uint8_t cachedDominantGreen = 18;
    std::uint8_t cachedDominantBlue = 20;
    std::vector<std::uint8_t> cachedArtBgra;
    int cachedBlurW = 0;
    int cachedBlurH = 0;
    std::vector<std::uint8_t> cachedBlurBgra;
    int ticksSinceMetaRefresh = 0;

    while (!stopRequested_.load()) {
        try {
            if (!manager) {
                manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                if (!manager) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(800));
                    continue;
                }
            }

            GlobalSystemMediaTransportControlsSession session = PickBestSession(manager);

            std::vector<PendingCommand> pending;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                pending.swap(commands_);
            }
            bool commandIssued = false;
            if (session && !pending.empty()) {
                commandIssued = true;
                for (const auto& cmd : pending) {
                    try {
                        switch (cmd.kind) {
                        case CommandKind::PlayPause:
                            session.TryTogglePlayPauseAsync().get();
                            break;
                        case CommandKind::Prev:
                            session.TrySkipPreviousAsync().get();
                            break;
                        case CommandKind::Next:
                            session.TrySkipNextAsync().get();
                            break;
                        case CommandKind::Seek: {
                            const auto tl = session.GetTimelineProperties();
                            const double start = TimeSpanToSeconds(tl.StartTime());
                            const double end = TimeSpanToSeconds(tl.EndTime());
                            if (end > start) {
                                const double targetSec = start + (end - start) * cmd.seekFraction;
                                const auto targetTicks = static_cast<int64_t>(targetSec * 10'000'000.0);
                                session.TryChangePlaybackPositionAsync(targetTicks).get();
                            }
                            break;
                        }
                        }
                    } catch (...) {}
                }
            }

            MediaSnapshot next{};
            if (session) {
                next.hasSession = true;
                next.snapshotTickMs = ::GetTickCount64();

                try {
                    next.sourceAppId = session.SourceAppUserModelId().c_str();
                    const auto playback = session.GetPlaybackInfo();
                    if (playback) {
                        next.isPlaying = (playback.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing);
                        const auto controls = playback.Controls();
                        next.canSeek = controls ? controls.IsPlaybackPositionEnabled() : false;
                    }

                    const auto timeline = session.GetTimelineProperties();
                    const double startSec = TimeSpanToSeconds(timeline.StartTime());
                    const double endSec = TimeSpanToSeconds(timeline.EndTime());
                    const double posSec = TimeSpanToSeconds(timeline.Position()) - startSec;
                    const double durSec = endSec - startSec;

                    if (std::isfinite(durSec) && durSec > 0.0) {
                        next.durationSeconds = durSec;
                        next.positionSeconds = std::clamp(posSec, 0.0, durSec);
                    }

                    const auto props = session.TryGetMediaPropertiesAsync().get();
                    if (props) {
                        next.title = props.Title().c_str();
                        next.artist = props.Artist().c_str();
                        next.album = props.AlbumTitle().c_str();

                        const std::wstring trackKey = next.sourceAppId + L"|" + next.title + L"|" + next.artist + L"|" + next.album;
                        const bool trackChanged = (trackKey != lastTrackKey);
                        const bool retryArt = (cachedArtBgra.empty() && (ticksSinceMetaRefresh % 4 == 0));

                        if (trackChanged || retryArt || commandIssued) {
                            if (trackChanged) {
                                lastTrackKey = trackKey;
                                cachedArtBgra.clear();
                                cachedArtW = 0;
                                cachedArtH = 0;
                                cachedDominantRed = 18;
                                cachedDominantGreen = 18;
                                cachedDominantBlue = 20;
                                cachedDominantRed = 18;
                                cachedDominantGreen = 18;
                                cachedDominantBlue = 20;
                                cachedBlurBgra.clear();
                                cachedBlurW = 0;
                                cachedBlurH = 0;
                                currentArtVersion = nextArtVersion++;
                            }

                            const auto rawBytes = ReadThumbnailBytes(props.Thumbnail());
                            if (!rawBytes.empty()) {
                                int w = 0;
                                int h = 0;
                                std::vector<std::uint8_t> decoded;
                                if (DecodeImageBytesToBgra(rawBytes, w, h, decoded)) {
                                    cachedArtW = w;
                                    cachedArtH = h;
                                    cachedArtBgra = std::move(decoded);
                                    ExtractDominantColor(cachedArtBgra, cachedArtW, cachedArtH,
                                        cachedDominantRed, cachedDominantGreen, cachedDominantBlue);
                                    BuildBlurredThumbnail(cachedArtBgra, cachedArtW, cachedArtH, cachedBlurW, cachedBlurH, cachedBlurBgra);
                                    currentArtVersion = nextArtVersion++;
                                }
                            }
                        }
                    }
                } catch (...) {
                    next.hasSession = false;
                }

                next.artVersion = currentArtVersion;
                next.artWidth = cachedArtW;
                next.artHeight = cachedArtH;
                next.artDominantRed = cachedDominantRed;
                next.artDominantGreen = cachedDominantGreen;
                next.artDominantBlue = cachedDominantBlue;
                next.blurredWidth = cachedBlurW;
                next.blurredHeight = cachedBlurH;
            } else {
                lastTrackKey.clear();
                cachedArtBgra.clear();
                cachedArtW = 0;
                cachedArtH = 0;
                cachedBlurBgra.clear();
                cachedBlurW = 0;
                cachedBlurH = 0;
                currentArtVersion = 0;
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                const bool artUpdated = (snapshot_.artVersion != next.artVersion);
                if (artUpdated) {
                    next.artBgra = cachedArtBgra;
                    next.blurredBgra = cachedBlurBgra;
                } else {
                    next.artBgra = std::move(snapshot_.artBgra);
                    next.blurredBgra = std::move(snapshot_.blurredBgra);
                }
                snapshot_ = std::move(next);
            }

            ++ticksSinceMetaRefresh;
            const int sleepMs = commandIssued ? 150 : 450;
            for (int elapsed = 0; elapsed < sleepMs && !stopRequested_.load(); elapsed += 50) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (!commands_.empty()) {
                        break;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        } catch (...) {
            manager = nullptr;
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
        }
    }

    try {
        winrt::uninit_apartment();
    } catch (...) {}
}

} // namespace voidshell
