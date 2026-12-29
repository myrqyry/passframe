// Independent synthetic producer: no installed display driver or game.
#include "../adapters/zako/shared_copy.hpp"
#include <cstdio>
#include <cstring>
#include <vector>
using namespace appbridge::vdd;
using namespace appbridge::vdd::win;
using Microsoft::WRL::ComPtr;
#define CHECK(x) do {if(!(x))fail("Fixture assertion: " #x,__LINE__);}while(0)
namespace {
constexpr unsigned width=37,height=19;
using Bytes=std::vector<uint8_t>;
struct Mapping {
    HANDLE handle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Metadata),nullptr);
    Metadata *write=handle?static_cast<Metadata*>(MapViewOfFile(handle,FILE_MAP_WRITE,0,0,sizeof(Metadata))):nullptr;
    const volatile Metadata *read=handle?static_cast<const volatile Metadata*>(MapViewOfFile(handle,FILE_MAP_READ,0,0,sizeof(Metadata))):nullptr;
    ~Mapping(){if(read)UnmapViewOfFile(const_cast<const Metadata*>(read));if(write)UnmapViewOfFile(write);if(handle)CloseHandle(handle);}
    void publish(Metadata m){
        write->sequence=m.sequence|1;
        MemoryBarrier();
        std::memcpy(write,&m,offsetof(Metadata,sequence));
        constexpr auto tail=offsetof(Metadata,adapter_low);
        std::memcpy(reinterpret_cast<uint8_t*>(write)+tail,reinterpret_cast<const uint8_t*>(&m)+tail,sizeof(m)-tail);
        MemoryBarrier();
        write->sequence=m.sequence;
    }
};
struct Device {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Device1> dev1;
    explicit Device(IDXGIAdapter1 *adapter){
        hrcheck(D3D11CreateDevice(adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,
                                D3D11_SDK_VERSION,dev.GetAddressOf(),nullptr,ctx.GetAddressOf()),"Fixture D3D11 device");
        hrcheck(dev.As(&dev1),"Fixture D3D11.1");
    }
};
struct Slot {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<IDXGIKeyedMutex> mutex;
    ComPtr<ID3D11Texture2D> imported;
    ComPtr<IDXGIKeyedMutex> imported_mutex;
    void open(Device &producer,Device &consumer,DXGI_FORMAT format){
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.MipLevels=1;d.ArraySize=1;d.Format=format;
        d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        d.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        hrcheck(producer.dev->CreateTexture2D(&d,nullptr,tex.GetAddressOf()),"Fixture create shared NT texture");
        hrcheck(tex.As(&mutex),"Fixture producer mutex");
        {
            ComPtr<IDXGIResource1> resource;
            hrcheck(tex.As(&resource),"Fixture query shared resource");
            HANDLE h=nullptr;
            hrcheck(resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ,nullptr,&h),"Fixture create read-only NT handle");
            const auto opened=consumer.dev1->OpenSharedResource1(h,IID_PPV_ARGS(imported.GetAddressOf()));
            CloseHandle(h);
            hrcheck(opened,"Fixture import read-only NT handle");
        }
        hrcheck(imported.As(&imported_mutex),"Fixture consumer mutex");
    }
    Bytes publish(Device &p,unsigned frame){
        CHECK(mutex->AcquireSync(0,0)==S_OK);
        Bytes bytes(width*height*4);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
            auto i=(y*width+x)*4;bytes[i]=uint8_t(frame*19+x*7+y);
            bytes[i+1]=uint8_t(frame*31+y*3+x);bytes[i+2]=uint8_t(frame*53+x+y*11);bytes[i+3]=uint8_t(frame+x*5+y*9);
        }
        p.ctx->UpdateSubresource(tex.Get(),0,nullptr,bytes.data(),width*4,0);
        p.ctx->Flush();
        CHECK(mutex->ReleaseSync(1)==S_OK);
        return bytes;
    }
};
void verify(Device &device,ID3D11Texture2D *texture,const Bytes &expected){
    D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);
    d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=d.MiscFlags=0;
    ComPtr<ID3D11Texture2D> stage;
    hrcheck(device.dev->CreateTexture2D(&d,nullptr,stage.GetAddressOf()),"Fixture readback texture");
    device.ctx->CopyResource(stage.Get(),texture);
    D3D11_MAPPED_SUBRESOURCE m{};
    hrcheck(device.ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&m),"Fixture map");
    bool match=m.RowPitch>=width*4;
    for(unsigned y=0;y<height&&match;++y)
        match=std::memcmp(static_cast<const uint8_t*>(m.pData)+y*m.RowPitch,expected.data()+y*width*4,width*4)==0;
    device.ctx->Unmap(stage.Get(),0);CHECK(match);
}
void run(IDXGIAdapter1 *adapter,DXGI_FORMAT format){
    Device producer(adapter),other(adapter);
    Device &consumer=other;
    DXGI_ADAPTER_DESC1 desc{};hrcheck(adapter->GetDesc1(&desc),"Fixture adapter LUID");
    Adapter luid{desc.AdapterLuid.LowPart,desc.AdapterLuid.HighPart};
    Mapping map;CHECK(map.read&&map.write);
    const auto freq=frequency();
    Metadata m{};m.magic=magic;m.version=1;m.width=width;m.height=height;m.format=format;
    m.metadata_size=sizeof(m);m.slots=3;m.sequence=0x10000;
    m.adapter_low=luid.low;m.adapter_high=luid.high;m.frequency=freq;
    auto publish=[&](unsigned slot,unsigned counter){
        m.slot=slot;m.counter=counter;m.sequence+=2;m.present_qpc=m.publish_qpc=qpc();map.publish(m);
    };
    auto read=[&](Metadata &out){return snapshot(map.read,out)&&valid_metadata(out,3,luid,freq,qpc(),freq*2);};
    std::array<Slot,3> slots;
    for(auto &s:slots)s.open(producer,consumer,format);
    std::array<ComPtr<ID3D11Texture2D>,max_slots> textures;
    for(unsigned i=0;i<3;++i)textures[i]=slots[i].imported;
    auto bytes=slots[0].publish(producer,1);publish(0,1);
    Metadata before{};CHECK(read(before));
    CopyReceiver receiver(consumer.dev.Get(),consumer.ctx.Get(),textures,before);
    // An actually held mutex must not be treated as a frame.
    CHECK(slots[0].mutex->AcquireSync(1,0)==S_OK);
    CHECK(receiver.copy(before,read)==CopyResult::busy);
    CHECK(slots[0].mutex->ReleaseSync(1)==S_OK);
    CHECK(receiver.copy(before,read)==CopyResult::copied);
    verify(consumer,receiver.completed(),bytes);
    CHECK(receiver.copy(before,read)==CopyResult::duplicate);
    // Reuse the producer slot, but the private copy is still immutable.
    slots[0].publish(producer,2);publish(0,2);
    verify(consumer,receiver.completed(),bytes);
    Metadata stale{};CHECK(read(stale));
    auto third=slots[1].publish(producer,3);publish(1,3);
    CHECK(receiver.copy(stale,read)==CopyResult::raced);
    verify(consumer,receiver.completed(),bytes);
    CHECK(read(before));CHECK(receiver.copy(before,read)==CopyResult::copied);
    verify(consumer,receiver.completed(),third);
    for(unsigned i=4;i<28;++i){
        const unsigned slot=i%3;
        auto pattern=slots[slot].publish(producer,i);publish(slot,i);
        CHECK(read(before));CHECK(receiver.copy(before,read)==CopyResult::copied);
        verify(consumer,receiver.completed(),pattern);
    }
    // Same dimensions, different channel generation: never reuse handles.
    m.sequence=0x20000;publish(m.slot,28);CHECK(read(before));
    CHECK(receiver.copy(before,read)==CopyResult::retired);
    CHECK(receiver.completed()==nullptr);
    // No data can be admitted from odd metadata.
    map.write->sequence|=1;CHECK(!read(before));
    std::printf("Fixture sealed NT import format=%u: 26 exact patterned frames, held/raced/duplicate/generation checks PASS\n",unsigned(format));
}
}
// Real Windows file mapping and the production snapshot reader, without
// a D3D device. Also executable in a compatible Wine prefix.
void mapping_test(){
    Mapping map;CHECK(map.read&&map.write);
    Metadata m{};
    m.magic=magic;m.version=1;m.width=37;m.height=19;m.format=87;
    m.metadata_size=sizeof(m);m.slots=3;m.sequence=0x10002;
    m.adapter_low=42;m.frequency=frequency();m.counter=1;
    m.present_qpc=m.publish_qpc=qpc();
    map.publish(m);
    Metadata result{};
    CHECK(snapshot(map.read,result)&&same_publication(m,result));
    CHECK(valid_metadata(result,3,{42,0},m.frequency,qpc(),m.frequency*2));
    map.write->sequence|=1;
    CHECK(!snapshot(map.read,result));CHECK(same_publication(m,result));
    m.counter=2;m.slot=2;m.sequence+=2;m.present_qpc=m.publish_qpc=qpc();
    map.publish(m);
    CHECK(snapshot(map.read,result)&&same_publication(m,result));
    m.sequence=0x20002;m.counter=1;m.width=23;
    map.publish(m);
    CHECK(snapshot(map.read,result)&&same_publication(m,result));
    CHECK(!snapshot(nullptr,result));
    std::puts("VDD metadata read-only mapping: publication, odd-sequence rejection, new generation PASS");
}
int main(int argc,char **argv){
    const bool mapping_only=argc==2&&std::strcmp(argv[1],"--mapping-only")==0;
    if(argc!=1&&!mapping_only)return 2;
    try {
        mapping_test();
        if(mapping_only)return 0;
        ComPtr<IDXGIFactory1> factory;hrcheck(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())),"Fixture factory");
        ComPtr<IDXGIAdapter1> adapter;hrcheck(factory->EnumAdapters1(0,adapter.GetAddressOf()),"Fixture adapter");
        DXGI_ADAPTER_DESC1 desc{};hrcheck(adapter->GetDesc1(&desc),"Fixture adapter description");
        CHECK(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE));
        run(adapter.Get(),DXGI_FORMAT_B8G8R8A8_UNORM);
        run(adapter.Get(),DXGI_FORMAT_R8G8B8A8_UNORM);
        return 0;
    }catch(const std::exception &e){std::fprintf(stderr,"VDD GPU fixture: %s\n",e.what());return 1;}
}
