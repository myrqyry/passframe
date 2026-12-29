#pragma once
// Windows-only synchronous diagnostic transaction. Not suitable for an OBS
// render callback. A future worker must own its immediate context and output.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <appbridge/vdd_channel.h>
#include <stdexcept>
#include <string>

namespace appbridge::vdd::win {
using Microsoft::WRL::ComPtr;
[[noreturn]] inline void fail(const char *where,unsigned long error=0) {
    throw std::runtime_error(std::string(where)+" ("+std::to_string(error)+")");
}
inline void hrcheck(HRESULT hr,const char *where) {
    if(FAILED(hr))fail(where,static_cast<unsigned long>(hr));
}
inline uint64_t qpc() {
    LARGE_INTEGER now{};
    if(!QueryPerformanceCounter(&now)||now.QuadPart<=0)fail("Read QPC");
    return static_cast<uint64_t>(now.QuadPart);
}
inline uint64_t frequency() {
    LARGE_INTEGER f{};
    if(!QueryPerformanceFrequency(&f)||f.QuadPart<=0)fail("Read QPC frequency");
    return static_cast<uint64_t>(f.QuadPart);
}
// Read-only mapping: no interlocked read-modify-write.
inline bool snapshot(const volatile Metadata *view,Metadata &result) noexcept {
    if(!view)return false;
    for(unsigned retry=0;retry<8;++retry){
        const uint32_t before=view->sequence;
        if(before&1)continue;
        MemoryBarrier();
        Metadata copy{};
        auto *dest=reinterpret_cast<unsigned char*>(&copy);
        auto *src=reinterpret_cast<const volatile unsigned char*>(view);
        for(size_t i=0;i<sizeof(copy);++i)dest[i]=src[i];
        MemoryBarrier();
        const uint32_t after=view->sequence;
        if(before==after&&copy.sequence==after){result=copy;return true;}
    }
    return false;
}
enum class CopyResult {copied,busy,raced,duplicate,retired};
class KeyLease {
    IDXGIKeyedMutex *mutex_;
public:
    explicit KeyLease(IDXGIKeyedMutex *m) noexcept:mutex_(m){}
    KeyLease(const KeyLease&)=delete;
    KeyLease& operator=(const KeyLease&)=delete;
    ~KeyLease(){if(mutex_)mutex_->ReleaseSync(0);}
    void release(){
        auto *m=mutex_;mutex_=nullptr;
        auto hr=m->ReleaseSync(0);
        if(hr!=S_OK)fail("Release producer slot",static_cast<unsigned long>(hr));
    }
};
class CopyReceiver {
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    std::array<ComPtr<ID3D11Texture2D>,max_slots> textures_;
    std::array<ComPtr<IDXGIKeyedMutex>,max_slots> mutexes_;
    ComPtr<ID3D11Texture2D> private_;
    ComPtr<ID3D11Query> completion_;
    Metadata epoch_;
    Cursor cursor_;
    bool available_=false,retired_=false;
    CopyResult retire() noexcept {available_=false;retired_=true;return CopyResult::retired;}
public:
    CopyReceiver(ID3D11Device *device,ID3D11DeviceContext *context,
                 const std::array<ComPtr<ID3D11Texture2D>,max_slots> &textures,const Metadata &epoch)
        :device_(device),context_(context),textures_(textures),epoch_(epoch) {
        // The caller has already validated the metadata against the adapter,
        // channel and clock. Recheck bounds before indexing or allocating.
        if(!device||!context||!valid_metadata(epoch,epoch.slots,{epoch.adapter_low,epoch.adapter_high},
                                              epoch.frequency,epoch.publish_qpc,0))
            fail("Invalid copy receiver epoch");
        D3D11_TEXTURE2D_DESC local{};
        for(unsigned i=0;i<epoch.slots;++i){
            if(!textures_[i])fail("Missing shared texture");
            D3D11_TEXTURE2D_DESC d{};textures_[i]->GetDesc(&d);
            ComPtr<ID3D11Device> owner;textures_[i]->GetDevice(owner.GetAddressOf());
            if(owner.Get()!=device||d.Width!=epoch.width||d.Height!=epoch.height||
               d.Format!=static_cast<DXGI_FORMAT>(epoch.format)||d.MipLevels!=1||d.ArraySize!=1||
               d.SampleDesc.Count!=1||d.SampleDesc.Quality!=0||!(d.MiscFlags&D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX))
                fail("Shared texture description differs from metadata/device");
            hrcheck(textures_[i].As(&mutexes_[i]),"Get keyed mutex");
            local=d;
        }
        local.Usage=D3D11_USAGE_DEFAULT;local.BindFlags=0;local.CPUAccessFlags=0;local.MiscFlags=0;
        hrcheck(device_->CreateTexture2D(&local,nullptr,private_.GetAddressOf()),"Allocate private GPU destination");
        D3D11_QUERY_DESC qdesc{D3D11_QUERY_EVENT,0};
        hrcheck(device_->CreateQuery(&qdesc,completion_.GetAddressOf()),"Create GPU completion query");
    }
    CopyReceiver(const CopyReceiver&)=delete;
    CopyReceiver& operator=(const CopyReceiver&)=delete;
    // Borrowed only until the next call to copy() or destruction. No
    // independent external lease, no cross-thread or OBS publication.
    ID3D11Texture2D *completed() const noexcept {return available_&&!retired_?private_.Get():nullptr;}
    template<class Read> CopyResult copy(const Metadata &before,Read read) {
        if(retired_)return CopyResult::retired;
        if(!same_epoch(before,epoch_)||cursor_.inspect(before)==Admission::reopen)return retire();
        if(!valid_metadata(before,epoch_.slots,{epoch_.adapter_low,epoch_.adapter_high},
                           epoch_.frequency,qpc(),epoch_.frequency*2))return CopyResult::raced;
        if(cursor_.inspect(before)==Admission::duplicate)return CopyResult::duplicate;
        auto *mutex=mutexes_[before.slot].Get();
        const auto result=acquire_result(mutex->AcquireSync(1,0));
        if(result==Acquire::busy)return CopyResult::busy;
        if(result!=Acquire::held){retire();fail("Keyed mutex broken");}
        KeyLease lease(mutex);
        try {
            Metadata held{};
            if(!read(held)||!same_publication(before,held)){
                lease.release();
                if(held.magic==magic&&!same_epoch(held,epoch_))return retire();
                return CopyResult::raced;
            }
            available_=false;
            context_->CopyResource(private_.Get(),textures_[before.slot].Get());
            context_->End(completion_.Get());
            context_->Flush();
            lease.release();
            const auto start=GetTickCount64();
            HRESULT done=S_FALSE;
            while(done==S_FALSE&&GetTickCount64()-start<1000){
                done=context_->GetData(completion_.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if(done==S_FALSE)Sleep(1);
            }
            if(done!=S_OK)fail("GPU copy completion failed or timed out",static_cast<unsigned long>(done));
            hrcheck(device_->GetDeviceRemovedReason(),"Check device");
            Metadata after{};
            if(!read(after)||!same_epoch(after,epoch_))return retire();
            if(!cursor_.commit(held))return retire();
            available_=true;return CopyResult::copied;
        }catch(...){retire();throw;}
    }
};
}
