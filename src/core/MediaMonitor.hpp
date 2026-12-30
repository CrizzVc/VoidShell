#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace voidshell {

struct MediaSnapshot {
    bool hasSession = false;
    bool isPlaying = false;
    bool canSeek = false;

    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring sourceAppId;

    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    ULONGLONG snapshotTickMs = 0;

    std::uint64_t artVersion = 0;
    int artWidth = 0;
    int artHeight = 0;
    std::uint8_t artDominantRed = 0;
    std::uint8_t artDominantGreen = 0;
    std::uint8_t artDominantBlue = 0;
    std::vector<std::uint8_t> artBgra; // Premultiplied BGRA (width * height * 4)

    int blurredWidth = 0;
    int blurredHeight = 0;
    std::vector<std::uint8_t> blurredBgra; // Downscaled & 3-pass blurred BGRA for card background

    double EstimatedPositionSeconds() const noexcept {
        if (!isPlaying || durationSeconds <= 0.0) {
            return positionSeconds;
        }
        const ULONGLONG now = ::GetTickCount64();
        const double delta = (now > snapshotTickMs) ? static_cast<double>(now - snapshotTickMs) / 1000.0 : 0.0;
        const double est = positionSeconds + delta;
        return est > durationSeconds ? durationSeconds : est;
    }
};

// Watches Windows Global System Media Transport Controls (Spotify, YouTube Music, Chrome, Apple Music, etc.).
class MediaMonitor {
public:
    MediaMonitor() = default;
    ~MediaMonitor();

    MediaMonitor(const MediaMonitor&) = delete;
    MediaMonitor& operator=(const MediaMonitor&) = delete;

    void Start();
    void Stop();

    MediaSnapshot GetSnapshot() const;

    // Lightweight metadata-only copy (skips copying album art pixels on every render frame).
    MediaSnapshot GetMetadataSnapshot() const;

    void TogglePlayPause();
    void PreviousTrack();
    void NextTrack();
    void SeekToFraction(double fraction);

private:
    enum class CommandKind {
        PlayPause,
        Prev,
        Next,
        Seek
    };

    struct PendingCommand {
        CommandKind kind = CommandKind::PlayPause;
        double seekFraction = 0.0;
    };

    void WorkerLoop();
    void EnqueueCommand(PendingCommand cmd);

    std::thread worker_;
    std::atomic<bool> stopRequested_{ false };

    mutable std::mutex mutex_;
    MediaSnapshot snapshot_{};
    std::vector<PendingCommand> commands_;
};

} // namespace voidshell
