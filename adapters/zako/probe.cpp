// Explicit, diagnostic-only consumer of a locally installed Zako VDD.
// No monitor creation, configuration writes, capture injection or driver install.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <winioctl.h>
#include "shared_copy.hpp"
#include <array>
#include <vector>
#include <stdexcept>
#include <string>
#include <cstdio>
#include <cstring>
#include <cstdlib>

using Microsoft::WRL::ComPtr;
using namespace appbridge::vdd;
using namespace appbridge::vdd::win;
namespace {
constexpr GUID control_guid{0xda9f8c2b,0x7e4f,0x49a1,{0x9d,0x4e,0x6f,0x2b,0x0e,0x1a,0x0c,0x4d}};
constexpr DWORD query_caps=CTL_CODE(FILE_DEVICE_UNKNOWN,0x802,METHOD_BUFFERED,FILE_READ_ACCESS);
constexpr DWORD open_channel=CTL_CODE(FILE_DEVICE_UNKNOWN,0x803,METHOD_BUFFERED,FILE_READ_DATA|FILE_WRITE_DATA);
static_assert(sizeof(void*)==8,"Only Windows x64 is qualified for the wire ABI");
struct Handle {
    HANDLE value=nullptr;
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    Handle()=default;
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
};
struct Devices {
    HDEVINFO value=INVALID_HANDLE_VALUE;
    ~Devices(){if(value!=INVALID_HANDLE_VALUE)SetupDiDestroyDeviceInfoList(value);}
};
void open_control(Handle &out) {
    Devices devices;
    devices.value=SetupDiGetClassDevsW(&control_guid,nullptr,nullptr,DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);
    if(devices.value==INVALID_HANDLE_VALUE)fail("Enumerate Zako device interfaces",GetLastError());
    SP_DEVICE_INTERFACE_DATA data{};data.cbSize=sizeof(data);
    if(!SetupDiEnumDeviceInterfaces(devices.value,nullptr,&control_guid,0,&data))
        fail("No installed Zako control interface",GetLastError());
    SP_DEVICE_INTERFACE_DATA extra{};extra.cbSize=sizeof(extra);
    if(SetupDiEnumDeviceInterfaces(devices.value,nullptr,&control_guid,1,&extra))
        fail("Multiple driver interfaces; refusing ambiguous device");
    if(GetLastError()!=ERROR_NO_MORE_ITEMS)fail("Check interface count",GetLastError());
    DWORD bytes=0;
    if(SetupDiGetDeviceInterfaceDetailW(devices.value,&data,nullptr,0,&bytes,nullptr)||
       GetLastError()!=ERROR_INSUFFICIENT_BUFFER||bytes<sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)||bytes>65536)
        fail("Query driver path",GetLastError());
    std::vector<unsigned char> path(bytes);
    auto *detail=reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(path.data());
    detail->cbSize=sizeof(*detail);
    if(!SetupDiGetDeviceInterfaceDetailW(devices.value,&data,detail,bytes,nullptr,nullptr))
        fail("Read driver path",GetLastError());
    out.value=CreateFileW(detail->DevicePath,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                          nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(out.value==INVALID_HANDLE_VALUE)fail("Open Zako control device",GetLastError());
}
struct Channel {
    Handle metadata,event;
    std::array<Handle,max_slots> handles;
    const volatile Metadata *view=nullptr;
    uint32_t slots=0;
    ~Channel(){if(view)UnmapViewOfFile(const_cast<const Metadata*>(view));}
    void open(HANDLE control,const Caps &caps,uint32_t monitor,Adapter adapter) {
        Request request{sizeof(Request),1,monitor,required_flags,GetCurrentProcessId(),caps.slots,
                        adapter.low,adapter.high,0};
        Response response{};DWORD bytes=0;
        if(!DeviceIoControl(control,open_channel,&request,sizeof(request),&response,sizeof(response),&bytes,nullptr))
            fail("Open sealed frame channel (active monitor and matching adapter required)",GetLastError());
        if(!valid_response(response,bytes,caps))
            fail("Malformed sealed channel response"); // exit; do not close unvalidated numeric handles
        slots=response.slots;
        metadata.value=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(response.metadata));
        event.value=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(response.event));
        for(uint32_t i=0;i<slots;++i)
            handles[i].value=reinterpret_cast<HANDLE>(static_cast<uintptr_t>(response.handles[i].texture));
        view=static_cast<const volatile Metadata*>(MapViewOfFile(metadata.value,FILE_MAP_READ,0,0,sizeof(Metadata)));
        if(!view)fail("Map read-only metadata",GetLastError());
    }
    bool snapshot(Metadata &result) const {return appbridge::vdd::win::snapshot(view,result);}
};
bool read_valid(Channel &channel,Metadata &m,Adapter adapter,uint64_t freq) {
    return channel.snapshot(m)&&valid_metadata(m,channel.slots,adapter,freq,qpc(),freq*2);
}
Metadata wait_snapshot(Channel &channel,Adapter adapter,uint64_t freq) {
    const auto start=GetTickCount64();
    while(GetTickCount64()-start<3000){
        Metadata m{};
        if(read_valid(channel,m,adapter,freq))return m;
        const auto result=WaitForSingleObject(channel.event.value,20);
        if(result!=WAIT_OBJECT_0&&result!=WAIT_TIMEOUT)fail("Wait frame-ready",GetLastError());
    }
    fail("No fresh supported SDR frame");
}
void run(uint32_t monitor,uint32_t adapter_index,unsigned frames) {
    ComPtr<IDXGIFactory1> factory;
    hrcheck(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())),"Create DXGI factory");
    ComPtr<IDXGIAdapter1> gpu;
    hrcheck(factory->EnumAdapters1(adapter_index,gpu.GetAddressOf()),"Enumerate explicitly selected adapter");
    DXGI_ADAPTER_DESC1 info{};
    hrcheck(gpu->GetDesc1(&info),"Read adapter description");
    if(info.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)fail("Software adapter rejected");
    Adapter adapter{info.AdapterLuid.LowPart,info.AdapterLuid.HighPart};
    if(!adapter.low&&!adapter.high)fail("Invalid adapter LUID");
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    hrcheck(D3D11CreateDevice(gpu.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                              nullptr,0,D3D11_SDK_VERSION,device.GetAddressOf(),nullptr,context.GetAddressOf()),"Create D3D11 device");
    ComPtr<ID3D11Device1> device1;
    hrcheck(device.As(&device1),"Query D3D11.1 device");
    Handle control;open_control(control);
    Caps caps{};DWORD bytes=0;
    if(!DeviceIoControl(control.value,query_caps,nullptr,0,&caps,sizeof(caps),&bytes,nullptr))
        fail("Sealed channel capability query",GetLastError());
    if(!valid_caps(caps,bytes))fail("Unsupported sealed channel ABI");
    const uint64_t freq=frequency();
    Channel anchor;anchor.open(control.value,caps,monitor,adapter);
    const Metadata initial=wait_snapshot(anchor,adapter,freq);
    // Open again while the first read-only view anchors the observed mode.
    // This narrows the negotiation race, but the v1 response carries no
    // explicit generation token. It cannot prove identity across a restart.
    Channel channel;channel.open(control.value,caps,monitor,adapter);
    const Metadata epoch=wait_snapshot(channel,adapter,freq);
    Metadata check{};
    if(!same_epoch(initial,epoch)||!read_valid(anchor,check,adapter,freq)||!same_epoch(check,epoch))
        fail("Display changed during negotiation; rerun");
    std::array<ComPtr<ID3D11Texture2D>,max_slots> textures;
    for(unsigned i=0;i<channel.slots;++i)
        hrcheck(device1->OpenSharedResource1(channel.handles[i].value,IID_PPV_ARGS(textures[i].GetAddressOf())),"Open sealed texture");
    if(!read_valid(channel,check,adapter,freq)||!same_epoch(check,epoch)||
       !read_valid(anchor,check,adapter,freq)||!same_epoch(check,epoch))
        fail("Display changed during texture import; rerun");
    CopyReceiver receiver(device.Get(),context.Get(),textures,epoch);
    unsigned captured=0;
    auto progress=GetTickCount64();
    while(captured<frames&&GetTickCount64()-progress<3000){
        const auto waited=WaitForSingleObject(channel.event.value,20);
        if(waited!=WAIT_OBJECT_0&&waited!=WAIT_TIMEOUT)fail("Wait frame-ready",GetLastError());
        Metadata before{};
        if(!read_valid(channel,before,adapter,freq))continue;
        const auto result=receiver.copy(before,[&](Metadata &m){return read_valid(channel,m,adapter,freq);});
        if(result==CopyResult::retired)fail("Channel retired; rerun");
        if(result!=CopyResult::copied)continue;
        const auto &held=before;
        ++captured;progress=GetTickCount64();
        std::printf("frame=%llu slot=%u generation=%u %ux%u present_qpc=%llu publish_qpc=%llu freq=%llu\n",
            static_cast<unsigned long long>(held.counter),held.slot,generation(held),held.width,held.height,
            static_cast<unsigned long long>(held.present_qpc),static_cast<unsigned long long>(held.publish_qpc),
            static_cast<unsigned long long>(held.frequency));
    }
    if(captured!=frames)fail("Frame progress timeout");
    std::printf("Copied %u sealed frames to a private GPU texture; no CPU pixel readback.\n",captured);
}
uint32_t number(const char *s,uint32_t max) {
    if(!s||!*s)fail("Expected an unsigned integer");
    uint64_t n=0;
    for(;*s;++s){if(*s<'0'||*s>'9')fail("Invalid integer");n=n*10+static_cast<unsigned>(*s-'0');if(n>max)fail("Integer exceeds bound");}
    return static_cast<uint32_t>(n);
}
}
int main(int argc,char **argv) {
    if(argc==2&&std::strcmp(argv[1],"--help")==0){
        std::puts("appbridge-vdd-probe MONITOR_INDEX DXGI_ADAPTER_INDEX FRAME_COUNT (1..600)");
        return 0;
    }
    try {
        if(argc!=4)fail("Expected explicit monitor index, adapter index, frame count; use --help");
        const auto monitor=number(argv[1],1024),adapter=number(argv[2],64),frames=number(argv[3],600);
        if(!frames)fail("Frame count must be positive");
        run(monitor,adapter,frames);
        return 0;
    }catch(const std::exception &e){std::fprintf(stderr,"AppBridge VDD: %s\n",e.what());return 1;}
}
