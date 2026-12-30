#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <libuvc/libuvc.h>
#include "mouth.h"
#include "discovery.h"

static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig; stopping=1; }
static long long ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000LL+t.tv_nsec/1000000;
}

typedef struct {
    int tx,discovery,paper;
    Discovery candidates;
    uint32_t pending_ip;
    unsigned pending_port;
    long long select_after;
    struct sockaddr_in dest;
    long long beat,last_ping;
} Network;

static int output(void *ctx,const uint8_t *p,size_t n) {
    Network *net=ctx;
    return sendto(net->tx,p,n,MSG_DONTWAIT,(void*)&net->dest,sizeof(net->dest))==(ssize_t)n;
}

static int cymple_start(Network *net,const char *pc) {
    net->tx=socket(AF_INET,SOCK_DGRAM,0);
    net->discovery=-1;
    if(net->tx<0) return -1;
    net->dest.sin_family=AF_INET;
    net->dest.sin_port=htons(23303);
    if (strcmp(pc,"auto")) {
        if (inet_pton(AF_INET,pc,&net->dest.sin_addr)!=1 || !is_private(ntohl(net->dest.sin_addr.s_addr))) {
            fprintf(stderr,"Use a private LAN IPv4 address for --pc.\n");
            errno=EINVAL; return -1;
        }
        printf("Fixed destination %s:23303\n",pc);
        return 0;
    }
    net->discovery=socket(AF_INET,SOCK_DGRAM,0);
    int one=1;
    struct sockaddr_in local={.sin_family=AF_INET,.sin_port=htons(23302)};
    struct ip_mreq group={.imr_multiaddr.s_addr=inet_addr("239.255.0.100"),
                          .imr_interface.s_addr=htonl(INADDR_ANY)};
    if (net->discovery<0 || setsockopt(net->discovery,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one)) ||
        bind(net->discovery,(void*)&local,sizeof(local)) ||
        setsockopt(net->discovery,IPPROTO_IP,IP_ADD_MEMBERSHIP,&group,sizeof(group))) return -1;
    puts("Waiting for Cymple on 239.255.0.100:23302. If unavailable, try --pc IP.");
    return 0;
}

static int cymple_ready(Network *net) {
    if (net->discovery<0) return 1;
    long long now=ms();
    if (net->dest.sin_addr.s_addr && now-net->beat>=5000) {
        puts("Heartbeat expired. Paused until the next heartbeat.");
        net->dest.sin_addr.s_addr=0;
    }
    for(int i=0;i<16;i++) {
        uint8_t b[16];
        struct sockaddr_in from={0};
        socklen_t sl=sizeof(from);
        ssize_t n=recvfrom(net->discovery,b,sizeof(b),MSG_DONTWAIT,(void*)&from,&sl);
        if(n<0) break;
        if (!is_heartbeat(b,n,ntohs(from.sin_port)) || !is_private(ntohl(from.sin_addr.s_addr))) continue;
        if(!net->dest.sin_addr.s_addr) {
            net->dest.sin_addr=from.sin_addr;
            printf("Discovered %s:23303\n",inet_ntoa(from.sin_addr));
        }
        if(net->dest.sin_addr.s_addr==from.sin_addr.s_addr) net->beat=now;
    }
    return net->dest.sin_addr.s_addr!=0;
}

static int paper_start(Network *net,const char *pc) {
    net->dest.sin_family=AF_INET;
    net->dest.sin_port=htons(PT_PORT);
    if (!pc) {fprintf(stderr,"Specify --pc auto or --pc <LAN IPv4>.\n");errno=EINVAL;return -1;}
    net->discovery=-1;
    if(strcmp(pc,"auto")==0) {
        net->discovery=socket(AF_INET,SOCK_DGRAM,0);
        int one=1;
        struct sockaddr_in local={.sin_family=AF_INET,.sin_port=htons(PT_PORT)};
        if(net->discovery<0 || setsockopt(net->discovery,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one)) ||
           bind(net->discovery,(void*)&local,sizeof(local))) {
            fprintf(stderr,"Discovery UDP 45454 unavailable. Select a fixed PC IP.\n");
            return -1;
        }
        puts("Listening for PaperTracker LAN announcements on UDP 45454");
    } else {
        if(inet_pton(AF_INET,pc,&net->dest.sin_addr)!=1 || !is_private(ntohl(net->dest.sin_addr.s_addr))) {
            errno=EINVAL;return -1;
        }
        printf("Waiting for PaperTracker at %s:%d\n",pc,PT_PORT);
    }
    net->tx=socket(AF_INET,SOCK_DGRAM,0);
    if(net->tx<0)return -1;
    net->beat=-1;net->last_ping=-2000;net->select_after=-1;
    return 0;
}

static int discover(Network *net,long long now) {
    Discovery *d=&net->candidates;
    for(int i=0;i<12;i++) {
        char b[8193];
        struct sockaddr_in src={0};
        socklen_t sl=sizeof(src);
        ssize_t n=recvfrom(net->discovery,b,sizeof(b),MSG_DONTWAIT,(void*)&src,&sl);
        if(n<0)break;
        uint32_t ip=ntohl(src.sin_addr.s_addr);
        if(is_private(ip))observe(d,ip,announcement(b,(size_t)n),now);
    }
    for(int i=0;i<8;i++) {
        Peer *p=&d->peers[i];
        if(!p->ip)continue;
        if(!live(now,p->reply) && now-p->seen>=5000){p->ip=0;continue;}
        if(now-p->ping<1500)continue;
        struct sockaddr_in to={.sin_family=AF_INET,.sin_port=htons(p->port),.sin_addr.s_addr=htonl(p->ip)};
        sendto(net->tx,PT_PROBE,sizeof(PT_PROBE)-1,MSG_DONTWAIT,(void*)&to,sizeof(to));
        p->ping=now;
    }
    for(int i=0;i<16;i++) {
        uint8_t b[64];
        struct sockaddr_in src={0};
        socklen_t sl=sizeof(src);
        ssize_t n=recvfrom(net->tx,b,sizeof(b),MSG_DONTWAIT,(void*)&src,&sl);
        if(n<0)break;
        if(is_ack(b,(int)n))ack(d,ntohl(src.sin_addr.s_addr),ntohs(src.sin_port),now);
    }
    int multiple=d->multiple;
    Peer *p=unique_peer(d,now);
    if(d->multiple && !multiple)puts("Multiple PaperTracker receivers. Paused. Select a fixed IP.");
    if(!p) {
        if(net->dest.sin_addr.s_addr)puts("Discovery paused. Releasing camera.");
        net->dest.sin_addr.s_addr=0;net->select_after=-1;
        return 0;
    }
    if(net->dest.sin_addr.s_addr==htonl(p->ip) && net->dest.sin_port==htons(p->port))return 1;
    if(net->pending_ip!=p->ip || net->pending_port!=p->port || net->select_after<0) {
        net->dest.sin_addr.s_addr=0;
        net->pending_ip=p->ip;net->pending_port=p->port;
        net->select_after=now+2200;
    }
    if(now<net->select_after)return 0;
    net->dest.sin_addr.s_addr=htonl(p->ip);
    net->dest.sin_port=htons(p->port);
    printf("Discovered PaperTracker at %s:%u\n",inet_ntoa(net->dest.sin_addr),p->port);
    return 1;
}

static int ready(Network *net) {
    if(!net->paper)return cymple_ready(net);
    long long now=ms();
    if(net->discovery>=0)return discover(net,now);
    if(now-net->last_ping>=1500) {
        output(net,(const uint8_t*)PT_PROBE,sizeof(PT_PROBE)-1);
        net->last_ping=now;
    }
    for(int i=0;i<16;i++) {
        uint8_t b[64];
        struct sockaddr_in src={0};
        socklen_t sl=sizeof(src);
        ssize_t n=recvfrom(net->tx,b,sizeof(b),MSG_DONTWAIT,(void*)&src,&sl);
        if(n<0)break;
        if(src.sin_addr.s_addr!=net->dest.sin_addr.s_addr || src.sin_port!=net->dest.sin_port || !is_ack(b,(int)n))continue;
        if(net->beat<0)puts("PaperTracker replied. Opening mouth camera.");
        net->beat=now;
    }
    if(live(now,net->beat))return 1;
    if(net->beat>=0) puts("PaperTracker timed out. Releasing camera.");
    net->beat=-1;
    return 0;
}

static int cymple_loopback(void) {
    Network net={.discovery=-1,.tx=socket(AF_INET,SOCK_DGRAM,0),
        .dest={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)}};
    int rx=socket(AF_INET,SOCK_DGRAM,0);
    socklen_t size=sizeof(net.dest);
    if (rx<0 || net.tx<0 || bind(rx,(void*)&net.dest,size) ||
        getsockname(rx,(void*)&net.dest,&size)) return 1;
    uint8_t pixels[128*96*2];
    for(unsigned i=0;i<sizeof(pixels);i++) pixels[i]=(uint8_t)((i*31)^(i>>5));
    Jpeg j;
    if(!encode_yuv(&j,pixels,sizeof(pixels),128,96,256,0) ||
       cymple_packetize(j.data,j.len,7,output,&net)!=1) return 1;
    for (size_t off=0;off<j.len;) {
        uint8_t p[1500];
        ssize_t n=recv(rx,p,sizeof(p),MSG_DONTWAIT);
        if(n<=CY_HEADER || n>CY_HEADER+CY_CHUNK || p[0]!=5 || p[1]!=0 || p[2]+256*p[3]!=n-4 ||
           (size_t)(p[4]+256*p[5])!=off || (size_t)(p[6]+256*p[7])!=j.len ||
           p[8]+256*p[9]!=n-CY_HEADER || p[10]!=2 || p[11]!=7 ||
           off+n-CY_HEADER>j.len || memcmp(p+CY_HEADER,j.data+off,n-CY_HEADER)) return 1;
        off+=n-CY_HEADER;
    }
    close(rx); close(net.tx);
    puts("PASS: YUYV -> JPEG -> Cymple V2 UDP loopback. No camera or PC used.");
    return 0;
}

static int paper_loopback(void) {
    Network net={.tx=socket(AF_INET,SOCK_DGRAM,0),
        .dest={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)}};
    int rx=socket(AF_INET,SOCK_DGRAM,0);
    socklen_t size=sizeof(net.dest);
    if (rx<0 || net.tx<0 || bind(rx,(void*)&net.dest,size) ||
        getsockname(rx,(void*)&net.dest,&size)) return 1;
    uint8_t pixels[128*96*2];
    for(unsigned i=0;i<sizeof(pixels);i++) pixels[i]=(uint8_t)((i*31)^(i>>5));
    Jpeg j;
    if(!encode_yuv(&j,pixels,sizeof(pixels),128,96,256,0) ||
       paper_packetize(j.data,j.len,7,output,&net)!=1) return 1;
    for (size_t off=0;off<j.len;) {
        uint8_t p[1500];
        ssize_t n=recv(rx,p,sizeof(p),MSG_DONTWAIT);
        if(n<=HEADER || n>HEADER+CHUNK || memcmp(p,"PT",2) || p[2]!=1 || p[3]!=1 ||
           p[4] || p[5] || get16(p+6)!=7 || get16(p+8)!=(j.len+CHUNK-1)/CHUNK ||
           get16(p+10)!=off/CHUNK || get16(p+12)!=(unsigned)n-HEADER || get16(p+14)!=0 ||
           off+n-HEADER>j.len || memcmp(p+HEADER,j.data+off,n-HEADER)) return 1;
        off+=n-HEADER;
    }
    close(rx); close(net.tx);
    puts("PASS: YUYV -> JPEG -> PaperTracker PT v1 UDP loopback. No camera or PC used.");
    return 0;
}

typedef struct {const char *name; enum uvc_frame_format format;} Format;
static const Format formats[]={{"mjpeg",UVC_FRAME_FORMAT_MJPEG},
    {"yuyv",UVC_FRAME_FORMAT_YUYV},{"uyvy",UVC_FRAME_FORMAT_UYVY}};
typedef struct {
    int list,device,width,height,fps,mode,probe;
    const char *pc;
} Options;

static int choose(uvc_context_t *ctx,const Options *opt,uvc_device_handle_t **handle) {
    uvc_device_t **list=NULL;
    int rc=uvc_get_device_list(ctx,&list);
    if(rc<0) {uvc_perror(rc,"USB list");return 1;}
    int count=0;
    uvc_device_t *chosen=NULL;
    for(int i=0;list[i];i++) {
        uvc_device_descriptor_t *d=NULL;
        if(uvc_get_device_descriptor(list[i],&d)<0) continue;
        int id=(int)(((uint32_t)d->idVendor<<16)|d->idProduct);
        printf("%04x:%04x  /dev/bus/usb/%03d/%03d  %s\n",d->idVendor,d->idProduct,
               uvc_get_bus_number(list[i]),uvc_get_device_address(list[i]),d->product?d->product:"UVC");
        if(!opt->device || opt->device==id) {count++;chosen=list[i];}
        uvc_free_device_descriptor(d);
    }
    int failed=0;
    if(!count) {
        fprintf(stderr,"No matching UVC camera. Check USB data cable, power and --device.\n");
        failed=1;
    } else if (!opt->list && count!=1) {
        fprintf(stderr,"Multiple cameras. Specify --device VID:PID or disconnect duplicates.\n");
        failed=1;
    } else if(!opt->list) {
        rc=uvc_open(chosen,handle);
        if(rc<0) {
            uvc_perror(rc,"Camera open failed");
            fprintf(stderr,"Check permissions on the USB node shown above and close other camera apps.\n");
            failed=1;
        }
    }
    uvc_free_device_list(list,1);
    return failed;
}

static int open_stream(uvc_device_handle_t *cam,const Options *opt,uvc_stream_handle_t **out) {
    const unsigned sizes[][2]={{320,240},{240,176},{640,480},{160,120}};
    const int rates[]={30,25,20,15,10,60};
    for(int i=0;i<(opt->width?1:4);i++) {
        int w=opt->width?opt->width:sizes[i][0], h=opt->height?opt->height:sizes[i][1];
        for(int r=0;r<(opt->fps?1:6);r++) {
            int fps=opt->fps?opt->fps:rates[r];
            for(int k=0;k<3;k++) {
                if(opt->mode>=0 && k!=opt->mode) continue;
                uvc_stream_ctrl_t ctrl={0};
                if(uvc_get_stream_ctrl_format_size(cam,&ctrl,formats[k].format,w,h,fps)<0) continue;
                uvc_stream_handle_t *s=NULL;
                int rc=uvc_stream_open_ctrl(cam,&s,&ctrl);
                if(rc<0) {uvc_perror(rc,"Open mode");continue;}
                rc=uvc_stream_start(s,NULL,NULL,0);
                if(rc>=0) {
                    *out=s;
                    printf("Camera: %dx%d %d FPS %s\n",w,h,fps,formats[k].name);
                    return 0;
                }
                uvc_perror(rc,"Start stream");
                uvc_stream_close(s);
            }
        }
    }
    fprintf(stderr,"No working mode. Check --modes and try --size 320x240 --fps 15 --format yuyv.\n");
    return 1;
}

static int capture(uvc_stream_handle_t *stream,Network *net,int probe) {
    long long start=ms(), tick=start, last=start;
    unsigned got=0,sent=0,dropped=0,valid=0;
    uint16_t index=0;
    Jpeg jpeg;
    while(!stopping) {
        uvc_frame_t *f=NULL;
        int rc=uvc_stream_get_frame(stream,&f,100000);
        if(rc<0 && rc!=UVC_ERROR_TIMEOUT) {uvc_perror(rc,"USB read"); return 1;}
        int connected=!probe && ready(net);
        if (!probe && !connected) return 2;  // release the USB interface while idle
        if(f && f->data && f->data_bytes) {
            got++;
            last=ms();
            if(connected || probe) {
                const uint8_t *data=NULL;
                size_t len=0;
                if(f->frame_format==UVC_FRAME_FORMAT_MJPEG) {
                    data=f->data;
                    len=f->data_bytes;
                } else if((f->frame_format==UVC_FRAME_FORMAT_YUYV || f->frame_format==UVC_FRAME_FORMAT_UYVY)
                    && encode_yuv(&jpeg,f->data,f->data_bytes,f->width,f->height,f->step,
                                  f->frame_format==UVC_FRAME_FORMAT_UYVY)) {
                    data=jpeg.data;
                    len=jpeg.len;
                }
                if(!jpeg_length(data,len)) dropped++;
                else {
                    valid++;
                    if(connected) {
                        int result = net->paper ? paper_packetize(data,len,index,output,net)
                                                : cymple_packetize(data,len,(uint8_t)index,output,net);
                        index++;
                        if(result==1) sent++;
                        else dropped++;
                    }
                }
            }
        }
        long long now=ms();
        if(now-tick>=2000) {
            printf("USB %.1f FPS | UDP %.1f FPS | dropped %u%s\n",
                got*1000.0/(now-tick),sent*1000.0/(now-tick),dropped,
                probe?" | local probe":connected?"":" | waiting for PC");
            if(dropped) fprintf(stderr,"Check network or try lower resolution / YUYV. JPEG limit 65535 bytes.\n");
            tick=now; got=sent=dropped=0;
        }
        if(probe && now-start>=5000) {
            printf("Probe: %u usable frames in 5 seconds. No network or recording.\n",valid);
            return valid?0:1;
        }
        if(now-last>6000) {fprintf(stderr,"No camera frames for 6 seconds.\n");return 1;}
    }
    return 0;
}

static void show_modes(uvc_device_handle_t *cam) {
    for(const uvc_format_desc_t *fmt=uvc_get_format_descs(cam);fmt;fmt=fmt->next) {
        for(const uvc_frame_desc_t *f=fmt->frame_descs;f;f=f->next) {
            printf("%.4s %ux%u FPS:",fmt->fourccFormat,f->wWidth,f->wHeight);
            if(f->intervals) {
                for(const uint32_t *p=f->intervals;*p;p++) printf(" %u",10000000/ *p);
            } else if(f->dwMinFrameInterval && f->dwMaxFrameInterval)
                printf(" %u..%u",10000000/f->dwMaxFrameInterval,10000000/f->dwMinFrameInterval);
            puts("");
        }
    }
}
static int usage(int rc) {
    puts("Frame UVC Tracking 1.0.0-rc1 | Steam Frame | single mouth camera\n"
         "  --list             List UVC devices only\n"
         "  --modes            Show supported resolutions and FPS\n"
         "  --self-test        Synthetic UDP loopback only\n"
         "  --probe            Local 5 second capture, no transmission\n"
         "  --device VID:PID   Select one camera (hex, e.g. 1234:abcd)\n"
         "  --target cymple|paper   Select exactly one receiver protocol\n"
         "  --pc auto|IPv4     LAN discovery (default) or fixed IPv4\n"
         "  --size 320x240     Restrict capture to one size\n"
         "  --fps 30           Restrict capture rate\n"
         "  --format mjpeg|yuyv|uyvy\n"
         "Use --pc on a trusted LAN. Ctrl+C stops.");
    return rc;
}
int main(int argc,char **argv) {
    setvbuf(stdout,NULL,_IOLBF,0);
    Options opt={.mode=-1,.pc="auto"};
    int paper=-1;
    int modes=0;
    for(int i=1;i<argc;i++) {
        const char *arg=argv[i];
        char extra;
        unsigned vid,pid;
        if(!strcmp(arg,"--help")) return usage(0);
        if(!strcmp(arg,"--self-test")) return cymple_loopback() || paper_loopback();
        if(!strcmp(arg,"--list")) {opt.list=1;continue;}
        if(!strcmp(arg,"--modes")) {modes=1;continue;}
        if(!strcmp(arg,"--probe")) {opt.probe=1;continue;}
        if(++i>=argc) return usage(2);
        if(!strcmp(arg,"--target")) {
            if(paper!=-1) return usage(2);
            if(!strcmp(argv[i],"cymple"))paper=0;
            else if(!strcmp(argv[i],"paper"))paper=1;
            else return usage(2);
        } else if(!strcmp(arg,"--device")) {
            if(sscanf(argv[i],"%4x:%4x%c",&vid,&pid,&extra)!=2 || !vid || vid>65535 || pid>65535) return usage(2);
            opt.device=(int)((vid<<16)|pid);
        } else if(!strcmp(arg,"--pc")) opt.pc=argv[i];
        else if(!strcmp(arg,"--size")) {
            if(sscanf(argv[i],"%4dx%4d%c",&opt.width,&opt.height,&extra)!=2 ||
               opt.width<1 || opt.height<1 || opt.width>8192 || opt.height>8192) return usage(2);
        } else if(!strcmp(arg,"--fps")) {
            if(sscanf(argv[i],"%3d%c",&opt.fps,&extra)!=1 || opt.fps<1 || opt.fps>240) return usage(2);
        } else if(!strcmp(arg,"--format")) {
            int k=0; while(k<3 && strcmp(argv[i],formats[k].name)) k++;
            if(k==3) return usage(2);
            opt.mode=k;
        } else return usage(2);
    }
    signal(SIGINT,stop);
    signal(SIGTERM,stop);
    Network net={.tx=-1,.discovery=-1,.paper=paper};
    if(!opt.list && !opt.probe && !modes) {
        if(paper<0)return usage(2);
        printf("Receiver: %s (%s)\n",paper?"PaperTracker":"Cymple",opt.pc);
        int rc=paper?paper_start(&net,opt.pc):cymple_start(&net,opt.pc);
        if(rc<0){perror("Network");return 1;}
    }
    // A background installation may precede Wi-Fi or camera attachment.
    // Never reserve the camera while waiting for a PC heartbeat.
    for (;;) {
        if (!opt.list && !opt.probe && !modes) {
            long long joined=ms();
            while (!stopping && !ready(&net)) {
                if(!paper && net.discovery>=0 && ms()-joined>15000) {
                    close(net.discovery);close(net.tx);
                    if(cymple_start(&net,opt.pc)<0){perror("Network");return 1;}
                    joined=ms();
                }
                usleep(100000);
            }
            if(stopping) return 0;
        }
        uvc_context_t *ctx=NULL;
        uvc_device_handle_t *cam=NULL;
        uvc_stream_handle_t *stream=NULL;
        int rc=uvc_init(&ctx,NULL);
        if(rc<0) {uvc_perror(rc,"USB init");return 1;}
        rc=choose(ctx,&opt,&cam);
        if(!rc && cam) {
            if(modes) show_modes(cam);
            else {
                rc=open_stream(cam,&opt,&stream);
                if(!rc) rc=capture(stream,&net,opt.probe);
            }
        }
        if(stream) uvc_stream_close(stream);
        if(cam) uvc_close(cam);
        uvc_exit(ctx);
        if (rc==2 && !stopping) continue;
        if(net.discovery>=0) close(net.discovery);
        if(net.tx>=0) close(net.tx);
        return rc;
    }
}
