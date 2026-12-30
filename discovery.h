#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Match only top-level discovery fields. Never use interface lists as destinations.
typedef struct { const char *p, *end; } Json;
typedef struct { const char *p; size_t n; } Slice;
static void ws(Json *j) {
    while(j->p<j->end && strchr(" \r\n\t",*j->p))j->p++;
}
static int take(Json *j,char c) {
    ws(j);
    if(j->p==j->end || *j->p!=c)return 0;
    j->p++;return 1;
}
static int str_field(Json *j,Slice *value) {
    if(!take(j,'"'))return 0;
    value->p=j->p;
    while(j->p<j->end) {
        char c=*j->p++;
        if(c=='"'){value->n=(size_t)(j->p-value->p-1);return 1;}
        if((unsigned char)c<32)return 0;
        if(c=='\\') {
            if(j->p==j->end)return 0;
            j->p++;
        }
    }
    return 0;
}
static int same(Slice v,const char *s) {
    return v.n==strlen(s) && !memcmp(v.p,s,v.n);
}
static int skip(Json *j,int depth) {
    ws(j);
    if(depth>12 || j->p==j->end)return 0;
    Slice tmp;
    if(*j->p=='"')return str_field(j,&tmp);
    if(*j->p=='{' || *j->p=='[') {
        char end=*j->p++=='{'?'}':']';
        if(take(j,end))return 1;
        do {
            if(end=='}' && (!str_field(j,&tmp) || !take(j,':')))return 0;
            if(!skip(j,depth+1))return 0;
        } while(take(j,','));
        return take(j,end);
    }
    const char *p=j->p;
    while(j->p<j->end && !strchr(",]} \r\n\t",*j->p))j->p++;
    return p!=j->p;
}
static int announcement(const char *bytes,size_t n) {
    if(n<2 || n>8192 || memchr(bytes,0,n))return 0;
    Json j={bytes,bytes+n};
    if(!take(&j,'{'))return 0;
    int action=0,port=0;
    do {
        Slice k,v;
        if(!str_field(&j,&k) || !take(&j,':'))return 0;
        if(same(k,"action")) {
            if(action || !str_field(&j,&v) || !same(v,"lan_announce"))return 0;
            action=1;
        } else if(same(k,"target_source_id")) {
            // Do not act on an announcement addressed to a paired client.
            ws(&j);
            if(j.end-j.p>=4 && !memcmp(j.p,"null",4))j.p+=4;
            else if(!str_field(&j,&v) || v.n)return 0;
        } else if(same(k,"udp_port")) {
            if(port)return 0;
            ws(&j);
            if(j.p<j.end && *j.p=='"') {
                if(!str_field(&j,&v))return 0;
            } else {
                v.p=j.p;
                while(j.p<j.end && *j.p>='0' && *j.p<='9')j.p++;
                v.n=(size_t)(j.p-v.p);
            }
            if(!v.n || v.n>5)return 0;
            for(size_t i=0;i<v.n;i++) {
                if(v.p[i]<'0' || v.p[i]>'9')return 0;
                port=port*10+v.p[i]-'0';
            }
            if(port<1024 || port>65535)return 0;
        } else if(!skip(&j,0))return 0;
    } while(take(&j,','));
    if(!take(&j,'}'))return 0;
    ws(&j);
    return action && j.p==j.end ? (port?port:PT_PORT) : 0;
}

typedef struct {
    uint32_t ip;
    unsigned port;
    long long seen, ping, reply;
} Peer;
typedef struct {
    Peer peers[8];
    long long overflow;
    int multiple;
} Discovery;
static Peer *find_peer(Discovery *d,uint32_t ip,unsigned port) {
    for(int i=0;i<8;i++)
        if(d->peers[i].ip==ip && d->peers[i].port==port)return &d->peers[i];
    return NULL;
}
static void observe(Discovery *d,uint32_t ip,unsigned port,long long now) {
    if(!is_private(ip) || !port)return;
    Peer *p=find_peer(d,ip,port);
    if(p){p->seen=now;return;}
    for(int i=0;i<8;i++) {
        p=&d->peers[i];
        if(!p->ip || (!live(now,p->reply) && now-p->seen>=5000)) {
            *p=(Peer){ip,port,now,-1500,-1};return;
        }
    }
    d->overflow=now+5000;
}
static void ack(Discovery *d,uint32_t ip,unsigned port,long long now) {
    Peer *p=find_peer(d,ip,port);
    if(p && p->ping>=0 && now-p->ping<2500)p->reply=now;
}
static Peer *unique_peer(Discovery *d,long long now) {
    Peer *candidate=NULL;
    d->multiple=now<d->overflow;
    for(int i=0;i<8;i++) {
        Peer *p=&d->peers[i];
        if(!p->ip || !live(now,p->reply))continue;
        if(candidate)d->multiple=1;
        candidate=p;
    }
    if(!candidate || d->multiple)return NULL;
    return candidate;
}
