#include "mouth.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
typedef struct { uint8_t *bytes; unsigned size,off,frame; } Check;

static int verify(void *user,const uint8_t *p,size_t size) {
    Check *v=user;
    assert(size>16 && size<=1200);
    unsigned n=(unsigned)size-16;
    assert(!memcmp(p,"PT",2) && p[2]==1 && p[3]==1 && p[4]==0 && p[5]==0);
    assert(get16(p+6)==(uint16_t)v->frame && get16(p+8)==(v->size+1183)/1184);
    assert(get16(p+10)==v->off/1184 && get16(p+12)==n && get16(p+14)==0);
    assert(!memcmp(p+16,v->bytes+v->off,n));
    v->off+=n;
    return 1;
}

#include "discovery.h"
static void test_discovery(void) {
    const char *ok="{\"hostname\":\"A\\\"B\", \"action\" : \"lan_announce\", \"interfaces\":[{\"address\":\"10.1.0.1\"}],\"target_source_id\":null,\"udp_port\":45454}";
    const char *other="{\"action\":\"lan_announce\",\"udp_port\":\"45456\",\"target_source_id\":\"\"}";
    const char *bad[]={"{\"action\":\"stream_state\"}","{\"action\":\"lan_announce\",\"udp_port\":90000}",
        "{\"action\":\"lan_announce\",\"target_source_id\":\"another\"}","{\"a\":{\"action\":\"lan_announce\"}}",
        "{\"action\":\"lan_announce\"}garbage","{\"action\":\"lan_announce\",\"udp_port\":22}"};
    assert(announcement(ok,strlen(ok))==45454 && announcement(other,strlen(other))==45456);
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!announcement(bad[i],strlen(bad[i])));
    for(size_t i=0;i<strlen(ok);i++)assert(!announcement(ok,i));
    Discovery d={0};
    uint32_t a=0xc0a80111,b=0xc0a80112;
    observe(&d,0x08080808,45454,0);assert(!d.peers[0].ip);
    observe(&d,a,45454,0);
    ack(&d,a,45454,1);assert(!unique_peer(&d,2));
    d.peers[0].ping=20;
    ack(&d,b,45454,21);ack(&d,a,45456,21); assert(!unique_peer(&d,22));
    ack(&d,a,45454,25);assert(unique_peer(&d,26)->ip==a);
    observe(&d,b,45454,900);
    d.peers[1].ping=910;ack(&d,b,45454,920);
    assert(!unique_peer(&d,930) && d.multiple);
    assert(unique_peer(&d,5025)->ip==b && !d.multiple);
    assert(!unique_peer(&d,5920));
    puts("PASS: LAN announcement, target filtering, probe reply, collision pause, timeout and IP change");
}

static int cy_verify(void *user,const uint8_t *p,size_t size) {
    Check *v=user;
    assert(size>12 && size<=1412);
    unsigned n=(unsigned)size-12;
    assert(p[0]==5 && !p[1] && (p[2]+256*p[3])==n+8);
    assert(p[4]+256*p[5]==v->off && p[6]+256*p[7]==v->size);
    assert(p[8]+256*p[9]==n && p[10]==2 && p[11]==(uint8_t)v->frame);
    assert(!memcmp(p+12,v->bytes+v->off,n));
    v->off+=n;
    return 1;
}

static void test_cymple(void) {
    uint8_t a[65540]={0xff,0xd8};
    int sizes[]={4,1399,1400,1401,5206,65535,65536};
    for (int i=0;i<7;i++) {
        int n=sizes[i];
        for(int j=2;j<n-2;j++) a[j]=(uint8_t)j;
        a[n-2]=0xff; a[n-1]=0xd9;
        Check check={a,n,0,254+i};
        int rc=cymple_packetize(a,n+3,(uint8_t)check.frame,cy_verify,&check);
        assert(rc==(n<=65535) && check.off==(rc?n:0));
    }
    assert(!jpeg_length(a,2) && !jpeg_length(NULL,9));
    uint8_t h[5]={0};
    assert(is_heartbeat(h,4,23303) && !is_heartbeat(h,5,23303) && !is_heartbeat(h,4,23302));
    h[0]=1; assert(!is_heartbeat(h,4,23303));
}

int main(void) {
    test_cymple();
    puts("PASS: Cymple V2 packetization, reassembly, frame wrap and heartbeat");
    test_discovery();
    uint8_t a[65540]={0xff,0xd8};
    int sizes[]={4,1183,1184,1185,5206,65535,65536};
    for (int i=0;i<7;i++) {
        int n=sizes[i];
        for(int j=2;j<n-2;j++) a[j]=(uint8_t)j;
        a[n-2]=0xff; a[n-1]=0xd9;
        Check check={a,n,0,65534+i};
        int rc=paper_packetize(a,n+3,(uint16_t)check.frame,verify,&check);
        assert(rc==(n<=65535) && check.off==(rc?n:0));
    }
    assert(!jpeg_length(a,2) && !jpeg_length(NULL,9));
    const uint8_t *h=(const uint8_t*)PT_ACK;
    assert(is_ack(h,15) && !is_ack(h,14) && !is_ack(h,16) && !is_ack((const uint8_t*)PT_PROBE,15));
    assert(!live(0,-1) && live(5999,1000) && !live(6000,1000));
    assert(is_private(0xc0a80102) && is_private(0xac100105) && is_private(0x0a000001));
    assert(!is_private(0xc0a801ff) && !is_private(0x08080808));
    Jpeg one,two;
    uint8_t raw[16*8*2]={0};
    for(int i=0;i<128;i++) raw[2*i]=(uint8_t)(i*2);
    assert(!encode_yuv(&one,raw,100,16,8,0,0));
    assert(encode_yuv(&one,raw,sizeof(raw),16,8,32,0));
    for(int i=0;i<128;i++) raw[2*i+1]=raw[2*i];
    assert(encode_yuv(&two,raw,sizeof(raw),16,8,0,1));
    assert(one.len==two.len && !memcmp(one.data,two.data,one.len));
    assert(jpeg_length(one.data,one.len)==one.len);
    FILE *f=fopen("build/test.jpg","wb");
    assert(f && fwrite(one.data,1,one.len,f)==one.len);
    fclose(f);
    puts("PASS: JPEG, YUYV/UYVY, packet lengths, reassembly, frame wrap, LAN and heartbeat checks");
}
