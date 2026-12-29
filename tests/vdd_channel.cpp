#include "appbridge/vdd_channel.h"
#include <cstdio>
#include <cstdlib>
using namespace appbridge::vdd;
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::abort();} } while(0)
int main(){
    Caps caps{32,1,7,3,128,0,0};
    CHECK(valid_caps(caps,32));
    CHECK(!valid_caps(caps,31));
    auto bad=caps;bad.flags=3;CHECK(!valid_caps(bad,32));
    bad=caps;bad.slots=9;CHECK(!valid_caps(bad,32));
    bad=caps;bad.metadata_size=64;CHECK(!valid_caps(bad,32));
    Response r{};r.size=168;r.version=1;r.flags=7;r.slots=3;r.metadata_size=128;
    r.metadata=101;r.event=102;r.handles[0].texture=103;r.handles[1].texture=104;r.handles[2].texture=105;
    CHECK(valid_response(r,168,caps));
    CHECK(!valid_response(r,167,caps));
    auto invalid=r;invalid.handles[2].texture=103;CHECK(!valid_response(invalid,168,caps));
    invalid=r;invalid.handles[2].texture=0;CHECK(!valid_response(invalid,168,caps));
    invalid=r;invalid.handles[7].texture=999;CHECK(!valid_response(invalid,168,caps));
    invalid=r;invalid.handles[0].texture=UINT64_MAX;CHECK(!valid_response(invalid,168,caps));
    invalid=r;invalid.metadata=invalid.event;CHECK(!valid_response(invalid,168,caps));
    Metadata m{};m.magic=magic;m.version=1;m.width=1920;m.height=1080;m.format=87;
    m.metadata_size=128;m.slots=3;m.slot=1;m.sequence=0x10002;
    m.counter=10;m.present_qpc=900;m.publish_qpc=950;m.frequency=1000;m.adapter_low=42;
    CHECK(valid_metadata(m,3,{42,0},1000,1000,1000));
    auto changed=m;changed.sequence|=1;CHECK(!valid_metadata(changed,3,{42,0},1000,1000,1000));
    changed=m;changed.sequence=2;CHECK(!valid_metadata(changed,3,{42,0},1000,1000,1000));
    changed=m;changed.hdr=1;CHECK(!valid_metadata(changed,3,{42,0},1000,1000,1000));
    changed=m;changed.format=10;CHECK(!valid_metadata(changed,3,{42,0},1000,1000,1000));
    changed=m;changed.width=16385;CHECK(!valid_metadata(changed,3,{42,0},1000,1000,1000));
    changed=m;changed.slot=3;CHECK(!valid_metadata(changed,3,{42,0},1000,1000,1000));
    CHECK(!valid_metadata(m,3,{43,0},1000,1000,1000));
    CHECK(!valid_metadata(m,3,{42,0},1001,1000,1000));
    CHECK(!valid_metadata(m,3,{42,0},1000,949,1000));
    CHECK(!valid_metadata(m,3,{42,0},1000,1951,1000));
    CHECK(same_publication(m,m));CHECK(same_epoch(m,m));
    changed=m;changed.counter++;CHECK(!same_publication(m,changed));
    changed=m;changed.slot=2;CHECK(!same_publication(m,changed));
    changed=m;changed.sequence+=2;CHECK(!same_publication(m,changed));
    changed=m;changed.sequence=0x20002;CHECK(!same_publication(m,changed));CHECK(!same_epoch(m,changed));
    Cursor cursor;
    CHECK(cursor.inspect(m)==Admission::fresh);CHECK(cursor.commit(m));
    CHECK(cursor.inspect(m)==Admission::duplicate);
    changed=m;changed.counter=9;CHECK(cursor.inspect(changed)==Admission::reopen);
    changed=m;changed.sequence=0x20002;changed.counter=1;CHECK(cursor.inspect(changed)==Admission::reopen);
    changed=m;changed.width=1280;CHECK(cursor.inspect(changed)==Admission::reopen);
    changed=m;changed.counter=11;changed.sequence+=2;changed.slot=2;CHECK(cursor.inspect(changed)==Admission::fresh);
    CHECK(cursor.commit(changed));CHECK(!cursor.commit(m));
    cursor.reset();CHECK(cursor.commit(m));
    CHECK(acquire_result(0)==Acquire::held);
    CHECK(acquire_result(258)==Acquire::busy);
    CHECK(acquire_result(128)==Acquire::broken);
    CHECK(acquire_result(-1)==Acquire::broken);
    std::puts("Zako sealed channel: ABI, negotiation, SDR/adapter/clock bounds, generation, publication identity, mutex results passed");
}
