#include "widgets/Cards.hpp"
#include <wrl/client.h>
#include <wincodec.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Devices.Geolocation.h>
#include <format>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Web.Http.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Power.h>
#include <future>
#include <map>
#include <array>
#include <algorithm>
#include <cmath>

namespace voidshell {
namespace {
using Microsoft::WRL::ComPtr;
using namespace D2D1;

struct Forecast {
    std::wstring city, temp, range;
    std::array<std::wstring,6> hour, degrees, icon;
};

std::wstring symbol(int code, bool day) {
    if (code < 2) return day ? L"☀" : L"☾";
    if (code <= 48) return L"☁";
    if (code >= 95) return L"ϟ";
    if ((code >= 71 && code <= 77) || code >= 85) return L"❄";
    return L"☂";
}

using winrt::Windows::Data::Json::JsonObject;

Forecast regionalForecast(const JsonObject& data) {
    Forecast f;
    auto now=data.GetNamedArray(L"current_condition").GetObjectAt(0);
    auto days=data.GetNamedArray(L"weather");
    auto today=days.GetObjectAt(0);
    f.city=data.GetNamedArray(L"nearest_area").GetObjectAt(0).GetNamedArray(L"areaName")
        .GetObjectAt(0).GetNamedString(L"value").c_str();
    f.temp=std::wstring(now.GetNamedString(L"temp_C"))+L"°";
    f.range=std::format(L"↑ {}°  ↓ {}°",today.GetNamedString(L"maxtempC").c_str(),
                        today.GetNamedString(L"mintempC").c_str());
    SYSTEMTIME local{};
    GetLocalTime(&local);
    // wttr.in supplies three-hour intervals.
    for (int i=0;i<6;++i) {
        int slot=(local.wHour+2)/3+i;
        auto period=days.GetObjectAt(slot/8).GetNamedArray(L"hourly").GetObjectAt(slot%8);
        int hour=std::stoi(period.GetNamedString(L"time").c_str())/100;
        int code=std::stoi(period.GetNamedString(L"weatherCode").c_str());
        f.hour[i]=std::format(L"{:02}",hour);
        f.degrees[i]=std::wstring(period.GetNamedString(L"tempC"))+L"°";
        if (code==113) f.icon[i]=hour>=6 && hour<18 ? L"☀" : L"☾";
        else if (code==200 || code>=386) f.icon[i]=L"ϟ";
        else if (code<=143 || code==248 || code==260) f.icon[i]=L"☁";
        else if ((code>=323 && code<=350) || code==227 || code==230) f.icon[i]=L"❄";
        else f.icon[i]=L"☂";
    }
    return f;
}

Forecast fetch(std::wstring city) {
    using namespace winrt::Windows;
    using Data::Json::JsonObject;
    winrt::init_apartment();
    struct Cleanup { ~Cleanup(){ winrt::uninit_apartment(); } } cleanup;
    Web::Http::HttpClient client;
    auto get = [&](std::wstring url) {
        auto op = client.GetStringAsync(Foundation::Uri(url));
        if (op.wait_for(std::chrono::seconds(12)) == Foundation::AsyncStatus::Started) {
            op.Cancel();
            throw std::runtime_error("timeout");
        }
        return JsonObject::Parse(op.GetResults());
    };
    std::wstring query=std::wstring(Foundation::Uri::EscapeComponent(city));
    auto backup=[&] { return regionalForecast(get(L"https://wttr.in/"+query+L"?format=j1")); };
    double lat=0,lon=0;
    if (city.empty()) {
        try {
            using namespace Devices::Geolocation;
            Geolocator locator;
            locator.DesiredAccuracy(PositionAccuracy::Default);
            auto position=locator.GetGeopositionAsync(std::chrono::minutes(15),std::chrono::seconds(6)).get();
            auto point=position.Coordinate().Point().Position();
            lat=point.Latitude;
            lon=point.Longitude;
            city=L"Mi ubicación";
            query=std::format(L"{:.2f},{:.2f}",lat,lon);
        } catch (const winrt::hresult_error&) {
            // With no coordinates wttr.in estimates the region from the connection.
            return backup();
        }
    } else {
        try {
            auto geo=get(L"https://geocoding-api.open-meteo.com/v1/search?count=1&language=es&name="+query)
                .GetNamedArray(L"results").GetObjectAt(0);
            lat=geo.GetNamedNumber(L"latitude");
            lon=geo.GetNamedNumber(L"longitude");
            city=geo.GetNamedString(L"name").c_str();
        } catch (const std::exception&) { return backup(); }
          catch (const winrt::hresult_error&) { return backup(); }
    }
    try {
    auto data=get(std::format(L"https://api.open-meteo.com/v1/forecast?latitude={:.2f}&longitude={:.2f}",lat,lon)+
        L"&timezone=auto&current=temperature_2m&daily=temperature_2m_max,temperature_2m_min&hourly=temperature_2m,weather_code,is_day&forecast_days=2");
    auto now = data.GetNamedObject(L"current");
    auto daily = data.GetNamedObject(L"daily");
    auto hourly = data.GetNamedObject(L"hourly");
    auto deg = [](double t){ return std::to_wstring(std::lround(t)) + L"°"; };
    Forecast f;
    f.city = city;
    f.temp = deg(now.GetNamedNumber(L"temperature_2m"));
    f.range = L"↑ " + deg(daily.GetNamedArray(L"temperature_2m_max").GetNumberAt(0)) +
              L"  ↓ " + deg(daily.GetNamedArray(L"temperature_2m_min").GetNumberAt(0));
    int start = std::stoi(std::wstring(now.GetNamedString(L"time")).substr(11,2));
    for (int i=0; i<6; ++i) {
        int j = start+i;
        f.hour[i] = std::wstring(hourly.GetNamedArray(L"time").GetStringAt(j)).substr(11,2);
        f.degrees[i] = deg(hourly.GetNamedArray(L"temperature_2m").GetNumberAt(j));
        f.icon[i] = symbol(int(hourly.GetNamedArray(L"weather_code").GetNumberAt(j)),
                           hourly.GetNamedArray(L"is_day").GetNumberAt(j) != 0);
    }
    return f;
    } catch (const std::exception&) { return backup(); }
      catch (const winrt::hresult_error&) { return backup(); }
}

using Levels = std::array<int,4>;
Levels batteries() {
    Levels result{-1,-1,-1,-1};
    SYSTEM_POWER_STATUS status{};
    if (GetSystemPowerStatus(&status) && status.BatteryLifePercent <= 100)
        result[0] = status.BatteryLifePercent;
    try {
        winrt::init_apartment();
        struct Cleanup { ~Cleanup(){ winrt::uninit_apartment(); } } cleanup;
        using namespace winrt::Windows::Devices;
        using Power::Battery;
        auto devices = Enumeration::DeviceInformation::FindAllAsync(Battery::GetDeviceSelector()).get();
        int i=0;
        for (auto device : devices) {
            auto battery = Battery::FromIdAsync(device.Id()).get();
            if (!battery) continue;
            auto report = battery.GetReport();
            auto left = report.RemainingCapacityInMilliwattHours();
            auto full = report.FullChargeCapacityInMilliwattHours();
            if (left && full && full.Value()>0)
                result[i++] = std::clamp(int(std::lround(100.0*left.Value()/full.Value())),0,100);
            if (i==4) break;
        }
    } catch (...) {}
    return result;
}

int cpuUsage() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle,&kernel,&user)) return -1;
    auto ticks=[](FILETIME t){ return (ULONGLONG(t.dwHighDateTime)<<32) | t.dwLowDateTime; };
    static ULONGLONG prevTotal=0, prevIdle=0;
    auto total=ticks(kernel)+ticks(user);
    auto elapsed=total-prevTotal;
    auto unused=ticks(idle)-prevIdle;
    bool ready=prevTotal && elapsed && unused<=elapsed;
    prevTotal=total;
    prevIdle=ticks(idle);
    return ready ? int(std::lround(100.0*(elapsed-unused)/elapsed)) : -1;
}

// Per-process engine counters share a physical engine. Report the busiest engine.
struct GpuUsage {
    PDH_HQUERY query{};
    PDH_HCOUNTER counter{};
    ~GpuUsage() { if (query) PdhCloseQuery(query); }
    int sample() {
        if (!query) {
            if (PdhOpenQueryW(nullptr,0,&query)!=ERROR_SUCCESS) return -1;
            if (PdhAddEnglishCounterW(query,L"\\GPU Engine(*)\\Utilization Percentage",0,&counter)!=ERROR_SUCCESS)
                return -1;
        }
        if (!counter || PdhCollectQueryData(query)!=ERROR_SUCCESS) return -1;
        DWORD bytes=0,n=0;
        if (PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&n,nullptr)!=PDH_MORE_DATA) return -1;
        std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> items(bytes/sizeof(PDH_FMT_COUNTERVALUE_ITEM_W)+1);
        if (PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&n,items.data())!=ERROR_SUCCESS) return -1;
        std::map<std::wstring,double> engines;
        double peak=-1;
        for (DWORD i=0;i<n;++i) {
            const auto& v=items[i].FmtValue;
            if (v.CStatus!=PDH_CSTATUS_VALID_DATA && v.CStatus!=PDH_CSTATUS_NEW_DATA) continue;
            std::wstring name=items[i].szName;
            auto start=name.find(L"luid_");
            if (start==std::wstring::npos) continue;
            auto& load=engines[name.substr(start)];
            load+=v.doubleValue;
            peak=std::max(peak,load);
        }
        return std::min(100,int(std::lround(peak)));
    }
};

Levels performance() {
    static GpuUsage gpu;
    MEMORYSTATUSEX mem{sizeof(mem)};
    int ram=GlobalMemoryStatusEx(&mem)?int(mem.dwMemoryLoad):-1;
    return {ram,gpu.sample(),cpuUsage(),-1};
}

Levels connections() {
    using namespace winrt::Windows::Networking::Connectivity;
    using namespace winrt::Windows::Devices::Radios;
    winrt::init_apartment();
    struct Cleanup { ~Cleanup(){ winrt::uninit_apartment(); } } cleanup;
    Levels result{-1,-1,-1,-1};
    try {
        auto profile=NetworkInformation::GetInternetConnectionProfile();
        result[0]=profile && profile.GetNetworkConnectivityLevel()==NetworkConnectivityLevel::InternetAccess ? 100 : 0;
    } catch (const winrt::hresult_error&) {}
    try {
        for (auto radio : Radio::GetRadiosAsync().get()) {
            if (radio.Kind()!=RadioKind::Bluetooth) continue;
            auto state=radio.State();
            if (state==RadioState::On) { result[1]=100; break; }
            if (state!=RadioState::Unknown) result[1]=0;
        }
    } catch (const winrt::hresult_error&) {}
    return result;
}

template<class T> struct Cache {
    T value{};
    std::future<T> job;
    ULONGLONG next = 0;
    bool failed = false;
    template<class F> void refresh(F task, unsigned interval) {
        auto now = GetTickCount64();
        if (job.valid()) {
            if (job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            try { value = job.get(); failed = false; }
            catch (...) { failed = true; }
            next = now + (failed ? 60000 : interval);
        }
        if (now >= next) job = std::async(std::launch::async,task);
    }
};

// Reduce the wallpaper to one sample per 16 screen pixels, then interpolate.
void wallpaper(ID2D1RenderTarget* rt, HWND window, D2D1_ROUNDED_RECT card) {
    static ComPtr<IWICBitmapSource> wallImage;
    static ULONGLONG next = 0;
    static int sw,sh;
    RECT monitor{};
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST), &mi)) return;
    monitor = mi.rcMonitor;
    int w = monitor.right-monitor.left, h = monitor.bottom-monitor.top;
    if (GetTickCount64() >= next || sw != w || sh != h) {
        sw=w; sh=h;
        next=GetTickCount64()+30000;
        wallImage.Reset();
        wchar_t path[MAX_PATH]{};
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICBitmapScaler> scaler;
        UINT x=0,y=0;
        if (!SystemParametersInfoW(SPI_GETDESKWALLPAPER,MAX_PATH,path,0) ||
            FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
            FAILED(factory->CreateDecoderFromFilename(path,nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder)) ||
            FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&x,&y)) || !x || !y ||
            FAILED(factory->CreateBitmapScaler(&scaler))) return;
        float scale = std::max(float(w)/x,float(h)/y)/16;
        if (FAILED(scaler->Initialize(frame.Get(),UINT(x*scale),UINT(y*scale),WICBitmapInterpolationModeFant))) return;
        ComPtr<IWICBitmapSource> converted;
        ComPtr<IWICBitmap> cached;
        if (SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA,scaler.Get(),&converted)) &&
            SUCCEEDED(factory->CreateBitmapFromSource(converted.Get(),WICBitmapCacheOnLoad,&cached))) wallImage=cached;
    }
    if (!wallImage) return;
    ComPtr<ID2D1Bitmap> bitmap;
    ComPtr<ID2D1BitmapBrush> brush;
    if (FAILED(rt->CreateBitmapFromWicBitmap(wallImage.Get(),&bitmap)) ||
        FAILED(rt->CreateBitmapBrush(bitmap.Get(),&brush))) return;
    RECT pos{};
    GetWindowRect(window,&pos);
    auto size=bitmap->GetSize();
    brush->SetTransform(Matrix3x2F::Scale(16,16)*Matrix3x2F::Translation(
        monitor.left-pos.left+w/2.f-size.width*8,monitor.top-pos.top+h/2.f-size.height*8));
    rt->FillRoundedRectangle(card,brush.Get());
}


struct Canvas {
    ID2D1RenderTarget* rt;
    IDWriteFactory* dw;
    float x,y,w,h;
    ComPtr<ID2D1SolidColorBrush> ink;
    Canvas(ID2D1RenderTarget* target,IDWriteFactory* factory,D2D1_RECT_F b)
        :rt(target),dw(factory),x(b.left+2),y(b.top+2),w(b.right-x-2),h(b.bottom-y-2) {
        rt->CreateSolidColorBrush(ColorF(ColorF::White),&ink);
    }
    void label(std::wstring text,float cx,float cy,float width,float size,bool leading=false,bool glyph=false) {
        ComPtr<IDWriteTextFormat> font;
        if (FAILED(dw->CreateTextFormat(glyph?L"Segoe UI Symbol":L"Segoe UI",nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,
            size,L"es-ES",&font))) return;
        font->SetTextAlignment(leading?DWRITE_TEXT_ALIGNMENT_LEADING:DWRITE_TEXT_ALIGNMENT_CENTER);
        font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        float left=x+w*(leading?cx:cx-width/2);
        rt->DrawText(text.data(),UINT32(text.size()),font.Get(),
            RectF(left,y+h*cy-size*.8f,left+w*width,y+h*cy+size*.8f),ink.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void base(UINT32 rgb,float alpha,HWND blur,bool border,bool visible=true) {
        float r=std::min(w,h)*.15f;
        auto card=RoundedRect(RectF(x,y,x+w,y+h),r,r);
        if (visible) {
            if (blur) wallpaper(rt,blur,card);
            ink->SetColor(ColorF(rgb,alpha*(blur?.61f:1.f)));
            rt->FillRoundedRectangle(card,ink.Get());
        }
        float light=((rgb>>16)*.299f+((rgb>>8)&255)*.587f+(rgb&255)*.114f);
        ink->SetColor(ColorF(visible && light>158?ColorF::Black:ColorF::White));
        if (border) rt->DrawRoundedRectangle(card,ink.Get(),1);
    }
};

void indicatorIcon(Canvas& c,Indicator id,float x,float y,float r) {
    auto ink=c.ink.Get();
    float weight=r*.059f;
    auto point=[&](float a,float b){return Point2F(x+r*a,y+r*b);};
    auto line=[&](float a,float b,float d,float e) {
        c.rt->DrawLine(point(a,b),point(d,e),ink,weight);
    };
    auto box=[&](float a,float b) {
        c.rt->DrawRoundedRectangle(RoundedRect(RectF(x-r*a,y-r*b,x+r*a,y+r*b),weight,weight),ink,weight);
    };
    switch (id) {
    case Indicator::Ram:
        box(.48f,.21f);
        for(int i=-1;i<=1;i++) {
            float u=i*.27f;
            c.rt->FillRectangle(RectF(x+r*(u-.09f),y-r*.11f,x+r*(u+.09f),y+r*.1f),ink);
        }
        for(int i=-3;i<=3;i++) line(i*.12f,.22f,i*.12f,.32f);
        break;
    case Indicator::Cpu:
        box(.32f,.32f);
        box(.17f,.17f);
        for(int i=-1;i<=1;i++) for(float side:{-1.f,1.f}) {
            line(i*.19f,.32f*side,i*.19f,.46f*side);
            line(.32f*side,i*.19f,.46f*side,i*.19f);
        }
        break;
    case Indicator::Gpu:
        box(.48f,.26f);
        for(float a:{-.22f,.22f}) {
            c.rt->DrawEllipse(Ellipse(point(a,0),r*.16f,r*.16f),ink,weight);
            line(a,-.14f,a,.14f);
            line(a-.14f,0,a+.14f,0);
        }
        line(-.35f,.36f,.21f,.36f);
        break;
    case Indicator::Internet:
        c.rt->DrawEllipse(Ellipse(point(0,0),r*.41f,r*.41f),ink,weight);
        c.rt->DrawEllipse(Ellipse(point(0,0),r*.19f,r*.41f),ink,weight);
        line(-.41f,0,.41f,0);
        break;
    case Indicator::Bluetooth:
        line(0,-.50f,0,.50f);
        for(float side:{-1.f,1.f}) {
            line(0,side*.48f,.27f,side*.24f);
            line(.27f,side*.24f,-.29f,-side*.26f);
        }
        break;
    default:
        box(.4f,.22f);
        line(.49f,-.1f,.49f,.1f);
        c.label(std::to_wstring(int(id)-int(Indicator::Battery1)+1),(x-c.x)/c.w,(y-c.y)/c.h,r/c.w,r*.34f);
    }
}

INT_PTR CALLBACK cityDialog(HWND dlg,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg==WM_INITDIALOG) {
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        SetWindowTextW(dlg,L"Ciudad · Vacío para automático");
        auto edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",reinterpret_cast<std::wstring*>(lp)->c_str(),
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,12,12,256,27,dlg,HMENU(100),nullptr,nullptr);
        SendMessageW(edit,EM_SETLIMITTEXT,80,0);
        CreateWindowW(L"BUTTON",L"Aceptar",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,
            170,50,98,27,dlg,HMENU(IDOK),nullptr,nullptr);
        SetFocus(edit);
        SendMessageW(edit,EM_SETSEL,0,-1);
        return FALSE;
    }
    if (msg==WM_COMMAND && LOWORD(wp)==IDOK) {
        wchar_t city[81]{};
        if (GetDlgItemTextW(dlg,100,city,81)==1) return TRUE;
        *reinterpret_cast<std::wstring*>(GetWindowLongPtrW(dlg,DWLP_USER))=city;
        EndDialog(dlg,IDOK);
        return TRUE;
    }
    if (msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL)) {
        EndDialog(dlg,IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
} // namespace

bool EditCity(HWND owner,std::wstring& city) {
    struct alignas(4) { DLGTEMPLATE dialog; WORD menu,klass,title; } form{};
    form.dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_CENTER;
    form.dialog.cx=200;
    form.dialog.cy=65;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&form.dialog,owner,cityDialog,
        reinterpret_cast<LPARAM>(&city))==IDOK;
}

VolumeState SystemVolume(VolumeAction action, float value) {
    struct Apartment {
        HRESULT result = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> output;
    ComPtr<IAudioEndpointVolume> volume;
    float level{};
    BOOL muted{};
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&devices))) ||
        FAILED(devices->GetDefaultAudioEndpoint(eRender,eMultimedia,&output)) ||
        FAILED(output->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_ALL,nullptr,
            reinterpret_cast<void**>(volume.GetAddressOf()))) ||
        FAILED(volume->GetMasterVolumeLevelScalar(&level)) || FAILED(volume->GetMute(&muted)))
        return {-1,true};
    if (action==VolumeAction::Mute) {
        if (SUCCEEDED(volume->SetMute(!muted,nullptr))) muted=!muted;
    } else if (action!=VolumeAction::Read) {
        float next=std::clamp(action==VolumeAction::Step ? level+value : value,0.f,1.f);
        if (SUCCEEDED(volume->SetMasterVolumeLevelScalar(next,nullptr))) {
            level=next;
            if (muted && next>0 && SUCCEEDED(volume->SetMute(FALSE,nullptr))) muted=FALSE;
        }
    }
    return {level,muted!=FALSE};
}

static void DrawVolumeBar(Canvas& c,const ClockConfig& cfg,HWND window) {
    auto rt=c.rt;
    auto brush=c.ink.Get();
    bool vertical=cfg.gridCols==1;
    float s=std::min(c.w,c.h);
    float radius=s*.30f;
    auto rect=RectF(c.x,c.y,c.x+c.w,c.y+c.h);
    auto bar=RoundedRect(rect,radius,radius);
    auto state=SystemVolume();
    float level=state.muted ? 0.f : state.level;
    bool light=((cfg.accentRgb>>16)*.299f+((cfg.accentRgb>>8)&255)*.587f+(cfg.accentRgb&255)*.114f)>155;
    auto fg=ColorF(light?0x242428u:0xF6F6F7u);
    auto bg=ColorF(cfg.accentRgb);
    if (cfg.showBackground) {
        if (cfg.blurArtBackground && window) wallpaper(rt,window,bar);
        brush->SetColor(ColorF(cfg.accentRgb,cfg.opacity*(cfg.blurArtBackground?.62f:1.f)));
        rt->FillRoundedRectangle(bar,brush);
    }
    float x=c.x+(vertical?c.w*.5f:s*.50f);
    float y=c.y+c.h-(vertical?s*.50f:c.h*.5f);
    auto speaker=[&](D2D1_COLOR_F color) {
        brush->SetColor(color);
        auto p=[&](float a,float b){return Point2F(x+a*s,y+b*s);};
        auto line=[&](float a,float b,float d,float e){rt->DrawLine(p(a,b),p(d,e),brush,s*.025f);};
        rt->FillRoundedRectangle(RoundedRect(RectF(x-s*.23f,y-s*.063f,x-s*.13f,y+s*.063f),s*.018f,s*.018f),brush);
        ComPtr<ID2D1Factory> factory;
        rt->GetFactory(&factory);
        ComPtr<ID2D1PathGeometry> cone;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(factory->CreatePathGeometry(&cone)) && SUCCEEDED(cone->Open(&sink))) {
            sink->BeginFigure(p(-.16f,-.06f),D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(p(-.055f,-.15f));
            sink->AddLine(p(-.055f,.15f));
            sink->AddLine(p(-.16f,.06f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            if (SUCCEEDED(sink->Close())) rt->FillGeometry(cone.Get(),brush);
        }
        if (level<=0) {
            line(.04f,-.07f,.18f,.07f);
            line(.04f,.07f,.18f,-.07f);
        } else {
            for (int i=0;i<3 && i<level*3;++i) {
                float r=.10f+.076f*i;
                auto wave=[&](float t){return p(-.025f+r*std::cos(t),r*std::sin(t));};
                for(int k=-8;k<8;++k) rt->DrawLine(wave(.09f*k),wave(.09f*(k+1)),brush,s*.023f);
            }
        }
    };
    speaker(fg);
    if (level>0) {
        auto fill=rect;
        if (vertical) fill.top=rect.bottom-level*c.h;
        else fill.right=rect.left+level*c.w;
        rt->PushAxisAlignedClip(fill,D2D1_ANTIALIAS_MODE_ALIASED);
        brush->SetColor(fg);
        rt->FillRoundedRectangle(bar,brush);
        speaker(bg);
        rt->PopAxisAlignedClip();
    }
    if (cfg.showBorder) {
        brush->SetColor(fg);
        rt->DrawRoundedRectangle(bar,brush,1);
    }
}

void DrawPanel(ID2D1RenderTarget* rt,IDWriteFactory* dw,D2D1_RECT_F b,const ClockConfig& cfg,HWND window) {
    Canvas c(rt,dw,b);
    if (!c.ink || c.w<6 || c.h<6) return;
    if (cfg.style==ClockStyle::Volume) return DrawVolumeBar(c,cfg,window);
    c.base(cfg.accentRgb,cfg.opacity,cfg.blurArtBackground?window:nullptr,cfg.showBorder,cfg.showBackground);
    auto brush=c.ink.Get();
    float s=std::min(c.h,c.w*.5f);
    auto radial=[](float x,float y,float radius,float tick) {
        float angle=tick*.104719755f;
        return Point2F(x+radius*std::sin(angle),y-radius*std::cos(angle));
    };
    if (cfg.style==ClockStyle::Dial) {
        float x=c.x+c.w/2,y=c.y+c.h/2,r=std::min(c.w,c.h)*.455f;
        brush->SetOpacity(.21f);
        rt->FillEllipse(Ellipse(Point2F(x,y),r,r),brush);
        for (int i=0;i<60;i++) {
            brush->SetOpacity(i%5?.48f:1.f);
            rt->DrawLine(radial(x,y,r*.96f,float(i)),radial(x,y,r*(i%5?.92f:.88f),float(i)),brush,r*.023f);
            if (!(i%5)) {
                auto p=radial(x,y,r*.73f,float(i));
                c.label(std::to_wstring(i?i/5:12),(p.x-c.x)/c.w,(p.y-c.y)/c.h,.29f,r*.24f);
            }
        }
        brush->SetOpacity(1);
        SYSTEMTIME t{};
        GetLocalTime(&t);
        auto hand=[&](float tick,float length,float weight) {
            rt->DrawLine(radial(x,y,-r*.09f,tick),radial(x,y,r*length,tick),brush,r*weight);
        };
        hand(t.wHour*5+t.wMinute/12.f,.53f,.074f);
        hand(t.wMinute+t.wSecond/60.f,.85f,.056f);
        if (cfg.showSeconds) hand(t.wSecond,.97f,.018f);
        rt->FillEllipse(Ellipse(Point2F(x,y),r*.067f,r*.067f),brush);
    } else if (cfg.style==ClockStyle::Batteries) {
        static Cache<Levels> power{Levels{-1,-1,-1,-1}}, stats{Levels{-1,-1,-1,-1}}, links{Levels{-1,-1,-1,-1}};
        int n=0;
        for (auto id:cfg.indicators) {
            if (id==Indicator::Empty) continue;
            ++n;
            if (!window) continue;
            if (id>=Indicator::Battery1) power.refresh(batteries,30000);
            else if (id==Indicator::Internet || id==Indicator::Bluetooth) links.refresh(connections,2000);
            else stats.refresh(performance,1);
        }
        if (!n) return;
        bool grid=cfg.gridCols!=4;
        int cols=grid?std::min(n,2):4, rows=(n+cols-1)/cols;
        float r=grid ? .395f*std::min(c.w/cols,c.h/rows) : std::min(c.w*.087f,c.h*.197f);
        int index=0;
        for (auto id:cfg.indicators) {
            if (grid && id==Indicator::Empty) continue;
            int row=index/cols, col=index%cols;
            int inRow=std::min(cols,n-row*cols);
            float u=.5f+(col-(inRow-1)*.5f)/cols;
            if (!grid) u=.146f+col*.236f;
            float v=grid?(row+.5f)/rows:.39f;
            ++index;
            int pct=-1;
            switch (id) {
            case Indicator::Empty: break;
            case Indicator::Ram: pct=stats.value[0]; break;
            case Indicator::Gpu: pct=stats.value[1]; break;
            case Indicator::Cpu: pct=stats.value[2]; break;
            case Indicator::Internet: pct=links.value[0]; break;
            case Indicator::Bluetooth: pct=links.value[1]; break;
            default: pct=power.value[int(id)-int(Indicator::Battery1)];
            }
            bool binary=id==Indicator::Internet || id==Indicator::Bluetooth;
            float x=c.x+c.w*u,y=c.y+c.h*v;
            brush->SetOpacity(.17f);
            rt->DrawEllipse(Ellipse(Point2F(x,y),r,r),brush,r*.18f);
            brush->SetOpacity(1);
            for (int k=0;k<pct;k++) {
                auto p=radial(x,y,r,k*.6f);
                rt->DrawLine(p,radial(x,y,r,(k+1)*.6f),brush,r*.18f);
                rt->FillEllipse(Ellipse(p,r*.09f,r*.09f),brush);
            }
            if (id==Indicator::Empty) continue;
            if (!grid) {
                if (pct<0 && window) continue;
                indicatorIcon(c,id,x,y,r*.88f);
                if (pct>=0) {
                    std::wstring value=binary?(pct?L"Sí":L"No"):std::to_wstring(pct)+L"%";
                    c.label(value,u,.77f,.23f,r*.68f);
                }
                continue;
            }
            bool label=r>=15;
            indicatorIcon(c,id,x,y-(label?r*.17f:0),r);
            if (label) {
                std::wstring value=pct<0?L"—":binary?(pct?L"Sí":L"No"):std::to_wstring(pct)+L"%";
                c.label(value,u,v+r*.52f/c.h,1.48f*r/c.w,.37f*r);
            }
        }
    } else {
        static std::map<std::wstring,Cache<Forecast>> forecasts;
        auto& cache=forecasts[cfg.city];
        if (window) cache.refresh([city=cfg.city]{return fetch(city);},900000);
        auto& f=cache.value;
        c.label(f.city.empty()?(cfg.city.empty()?L"Mi ubicación":cfg.city):f.city,.05f,.15f,.68f,s*.11f,true);
        if (f.temp.empty()) {
            c.label(cache.failed?L"Clima no disponible":window?L"Consultando…":L"Clima",.5f,.46f,.96f,s*.14f);
            c.label(L"Pulsa para cambiar ciudad",.5f,.78f,.96f,s*.105f);
            return;
        }
        c.label(f.temp,.04f,.34f,.49f,s*.28f,true);
        c.label(f.icon[0],.89f,.17f,.2f,s*.17f,false,true);
        c.label(f.range,.78f,.38f,.43f,s*.095f);
        for(int i=0;i<6;i++) {
            float u=.08f+i*.168f;
            c.label(f.hour[i],u,.565f,.16f,s*.084f);
            c.label(f.icon[i],u,.715f,.16f,s*.145f,false,true);
            c.label(f.degrees[i],u,.875f,.16f,s*.099f);
        }
    }
}


} // namespace voidshell
