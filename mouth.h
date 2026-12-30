#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#include "stb_image_write.h"

enum { WIDTH=240, HEIGHT=176, MAX_JPEG=65535, CHUNK=1184, HEADER=16 };
typedef struct {
    uint8_t data[MAX_JPEG];
    size_t len;
    int overflow;
} Jpeg;

static void collect(void *user, void *data, int size) {
    Jpeg *j=user;
    if (size<0 || (size_t)size > MAX_JPEG-j->len) {
        j->overflow=1;
        return;
    }
    memcpy(j->data+j->len,data,size);
    j->len+=size;
}

// Packed YUYV/UYVY. Sample the luma plane at the target mouth resolution.
static int encode_yuv(Jpeg *j,const uint8_t *raw,size_t len,unsigned w,unsigned h,
                      size_t stride,int uyvy) {
    if (!raw || !w || !h || w>8192 || h>8192 || (w&1)) return 0;
    if (!stride) stride=w*2;
    if (stride<w*2 || stride>len/h) return 0;
    uint8_t gray[HEIGHT*WIDTH];
    for (unsigned y=0;y<HEIGHT;y++) {
        const uint8_t *row=raw+((2*y+1)*h/(2*HEIGHT))*stride;
        for (unsigned x=0;x<WIDTH;x++)
            gray[y*WIDTH+x]=row[2*((2*x+1)*w/(2*WIDTH))+uyvy];
    }
    j->len=0;
    j->overflow=0;
    return stbi_write_jpg_to_func(collect,j,WIDTH,HEIGHT,1,gray,80) && !j->overflow;
}

static size_t jpeg_length(const uint8_t *b,size_t n) {
    if (!b || n<4 || b[0]!=255 || b[1]!=216) return 0;
    while (n>=4 && (b[n-2]!=255 || b[n-1]!=217)) n--;
    return n>=4 && n<=MAX_JPEG ? n : 0;
}
static void put16(uint8_t *p,unsigned v) {p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static unsigned get16(const uint8_t *p) {return (unsigned)p[0]*256+p[1];}
typedef int (*Sink)(void *,const uint8_t *,size_t);

// Match the PT v1 FACE video datagrams produced by Frames.Send.
static int paper_packetize(const uint8_t *data,size_t len,uint16_t index,Sink sink,void *user) {
    size_t total=jpeg_length(data,len);
    if (!total) return 0;
    uint8_t p[HEADER+CHUNK]={'P','T',1,1,0,0};
    put16(p+6,index);
    put16(p+8,(unsigned)((total+CHUNK-1)/CHUNK));
    for(unsigned offset=0;offset<total;offset+=CHUNK) {
        unsigned n=(unsigned)total-offset;
        if(n>CHUNK)n=CHUNK;
        put16(p+10,offset/CHUNK);
        put16(p+12,n);
        memcpy(p+HEADER,data+offset,n);
        if(!sink(user,p,HEADER+n))return -1;
    }
    return 1;
}

#define PT_PORT 45454
#define PT_PROBE "PTRACKER_PROBE_V1"
#define PT_ACK "PTRACKER_ACK_V1"
static int is_ack(const uint8_t *b,int n) {
    return n==(int)sizeof(PT_ACK)-1 && memcmp(b,PT_ACK,sizeof(PT_ACK)-1)==0;
}
static int live(long long now,long long beat) {return beat>=0 && now-beat<5000;}

static int is_private(uint32_t ip) {
    return (ip&255)!=255 && (ip>>24==10 || ip>>20==0xac1 || ip>>16==0xc0a8);
}

enum { CY_HEADER=12, CY_CHUNK=1400 };
static void le16(uint8_t *p,unsigned v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }


static int cymple_packetize(const uint8_t *data,size_t len,uint8_t index,Sink sink,void *user) {
    size_t total=jpeg_length(data,len);
    if (!total) return 0;
    uint8_t p[CY_HEADER+CY_CHUNK];
    for (unsigned offset=0;offset<total;offset+=CY_CHUNK) {
        unsigned n=(unsigned)total-offset;
        if (n>CY_CHUNK) n=CY_CHUNK;
        // Project_Cymple MSG_WLAN_IMAGE_V2_S, TLV length excludes the first four bytes.
        le16(p,5); le16(p+2,n+8); le16(p+4,offset);
        le16(p+6,(unsigned)total); le16(p+8,n);
        p[10]=2; p[11]=index;
        memcpy(p+CY_HEADER,data+offset,n);
        if (!sink(user,p,CY_HEADER+n)) return -1;
    }
    return 1;
}

static int is_heartbeat(const uint8_t *b,int n,unsigned port) {
    return n==4 && port==23303 && !(b[0]|b[1]|b[2]|b[3]);
}
