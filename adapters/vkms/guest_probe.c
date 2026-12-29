/* Diagnostic only: actual VKMS KMS scanout, never open a host display. */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <sys/ioctl.h>

struct buffer {
    struct drm_mode_create_dumb create;
    uint32_t fb;
    void *map;
};
static int make_buffer(int fd, struct buffer *b, uint32_t width, uint32_t height, uint32_t color)
{
    b->create=(struct drm_mode_create_dumb){.width=width,.height=height,.bpp=32};
    if(drmIoctl(fd,DRM_IOCTL_MODE_CREATE_DUMB,&b->create))return -1;
    uint32_t handles[4]={b->create.handle}, pitches[4]={b->create.pitch}, offsets[4]={0};
    if(drmModeAddFB2(fd,width,height,DRM_FORMAT_XRGB8888,handles,pitches,offsets,&b->fb,0))return -1;
    struct drm_mode_map_dumb m={.handle=b->create.handle};
    if(drmIoctl(fd,DRM_IOCTL_MODE_MAP_DUMB,&m))return -1;
    b->map=mmap(NULL,b->create.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,m.offset);
    if(b->map==MAP_FAILED)return -1;
    for(uint32_t y=0;y<height;y++){
        uint32_t *row=(uint32_t*)((char*)b->map+y*b->create.pitch);
        for(uint32_t x=0;x<width;x++)row[x]=color ^ (((x/64+y/64)&1)?0x00303030:0);
    }
    return 0;
}
static void release_buffer(int fd,struct buffer *b)
{
    if(b->map && b->map!=MAP_FAILED)munmap(b->map,b->create.size);
    if(b->fb)drmModeRmFB(fd,b->fb);
    if(b->create.handle){struct drm_mode_destroy_dumb d={.handle=b->create.handle};drmIoctl(fd,DRM_IOCTL_MODE_DESTROY_DUMB,&d);}
}
#include "writeback.h"
static int sample_crc(const char *dir,char *out,size_t size)
{
    char path[256],line[256];
    snprintf(path,sizeof(path),"%s/control",dir);
    int c=open(path,O_WRONLY|O_CLOEXEC);
    if(c<0)return -1;
    int ok=-1;
    if(write(c,"auto",4)!=4)goto done;
    snprintf(path,sizeof(path),"%s/data",dir);
    int f=open(path,O_RDONLY|O_CLOEXEC);
    if(f<0)goto done;
    unsigned long long prev=0;
    char crc[128],last[128]={0};
    for(int i=0;i<4;i++){
        unsigned long long frame=0;
        ssize_t n=read(f,line,sizeof(line)-1);
        if(n<=0)goto close_data;
        line[n]=0;
        if(sscanf(line,"%llx %127s",&frame,crc)!=2){fprintf(stderr,"Invalid CRC entry: %s\n",line);goto close_data;}
        printf("VKMS_CRC frame=%llu value=%s\n",frame,crc);
        if(i && frame<=prev)goto close_data;
        prev=frame;
        if(i>=2 && last[0] && strcmp(last,crc))goto close_data;
        if(i>=1)snprintf(last,sizeof(last),"%s",crc);
    }
    snprintf(out,size,"%s",last);ok=0;
close_data:
    close(f);
done:
    /* Closing crc/data disables sampling in DRM. */
    close(c);return ok;
}
int main(int argc,char **argv)
{
    const int negative=argc==4 && !strcmp(argv[3],"--same-pattern");
    if(argc!=3 && !negative){fprintf(stderr,"usage: guest-probe CARD CRC-DIRECTORY [--same-pattern]\n");return 2;}
    setvbuf(stdout,NULL,_IONBF,0);
    int fd=open(argv[1],O_RDWR|O_CLOEXEC);
    if(fd<0){perror("open");return 1;}
    drmVersionPtr v=drmGetVersion(fd);
    if(!v || strcmp(v->name,"vkms")){fprintf(stderr,"not VKMS\n");if(v)drmFreeVersion(v);close(fd);return 1;}
    drmFreeVersion(v);
    drmModeRes *r=drmModeGetResources(fd);
    if(!r){perror("resources");close(fd);return 1;}
    drmModeConnector *conn=NULL;
    drmModeModeInfo mode={0};
    uint32_t crtc=0;
    for(int i=0;i<r->count_connectors && !conn;i++){
        drmModeConnector *c=drmModeGetConnector(fd,r->connectors[i]);
        if(!c)continue;
        if(c->connection==DRM_MODE_CONNECTED && c->connector_type==DRM_MODE_CONNECTOR_VIRTUAL){
            for(int j=0;j<c->count_modes;j++){
                if(c->modes[j].hdisplay==1280 && c->modes[j].vdisplay==720 && c->modes[j].vrefresh==60){
                    mode=c->modes[j];conn=c;break;
                }
            }
        }
        if(c!=conn)drmModeFreeConnector(c);
    }
    if(conn){
        for(int i=0;i<conn->count_encoders && !crtc;i++){
            drmModeEncoder *e=drmModeGetEncoder(fd,conn->encoders[i]);
            if(!e)continue;
            for(int j=0;j<r->count_crtcs && j<32;j++)if(e->possible_crtcs&(1u<<j)){crtc=r->crtcs[j];break;}
            drmModeFreeEncoder(e);
        }
    }
    int rc=1,active=0,wb_active=0;
    struct writeback wb={0};
    struct buffer a={0},b={0},capture={0};
    if(!conn || !crtc){fprintf(stderr,"No connected virtual 1280x720@60 mode\n");goto done;}
    printf("VKMS_CONNECTOR id=%u crtc=%u mode=%ux%u@%u\n",conn->connector_id,crtc,mode.hdisplay,mode.vdisplay,mode.vrefresh);
    if(make_buffer(fd,&a,1280,720,0x00c02010) || make_buffer(fd,&b,1280,720,negative?0x00c02010:0x0010c020)){perror("buffer");goto done;}
    if(make_buffer(fd,&capture,1280,720,0) || setup_writeback(fd,crtc,&wb)){fprintf(stderr,"Writeback setup failed\n");goto done;}
    uint32_t id=conn->connector_id;
    char crc[3][128];
    struct buffer *seq[]={&a,&b,&a};
    for(int i=0;i<3;i++){
        if(drmModeSetCrtc(fd,crtc,seq[i]->fb,0,0,&id,1,&mode)){perror("modeset");goto done;}
        active=1;
        drmModeCrtc *current=drmModeGetCrtc(fd,crtc);
        if(!current || !current->mode_valid || current->buffer_id!=seq[i]->fb || current->width!=1280 || current->height!=720){
            if(current)drmModeFreeCrtc(current);
            fprintf(stderr,"mode readback mismatch\n");goto done;
        }
        drmModeFreeCrtc(current);
        usleep(100000);
        if(sample_crc(argv[2],crc[i],sizeof(crc[i]))){perror("crc");goto done;}
        printf("VKMS_SCANOUT sequence=%d crc=%s\n",i,crc[i]);
        wb_active=1;
        if(capture_writeback(fd,&wb,crtc,&capture))goto done;
        const uint32_t expected=(i==1 && !negative)?0x0010c020:0x00c02010;
        const size_t mismatches=mismatched_pixels(&capture,1280,720,expected);
        const size_t wrong=mismatched_pixels(&capture,1280,720,expected^0x00ffffff);
        printf("VKMS_WRITEBACK_PIXELS sequence=%d pixels=921600 mismatches=%zu wrong_pattern_mismatches=%zu\n",i,mismatches,wrong);
        if(mismatches || wrong!=921600)goto done;
        if(detach_writeback(fd,&wb)){perror("detach writeback");goto done;}
        wb_active=0;
    }
    if(!strcmp(crc[0],crc[1]) && !strcmp(crc[0],crc[2])){
        puts("VKMS_SCANOUT_REJECT_IDENTICAL");rc=3;goto done;
    }
    if(!strcmp(crc[0],crc[1]) || strcmp(crc[0],crc[2]) || negative){fprintf(stderr,"CRC lineage mismatch\n");goto done;}
    puts("VKMS_WRITEBACK_PASS");
    rc=0;
done:
    if(wb_active && detach_writeback(fd,&wb)){perror("detach writeback");rc=1;}
    if(active && drmModeSetCrtc(fd,crtc,0,0,0,NULL,0,NULL)){perror("disable");rc=1;}
    if(active){
        drmModeCrtc *current=drmModeGetCrtc(fd,crtc);
        if(!current || current->mode_valid)rc=1;
        if(current)drmModeFreeCrtc(current);
    }
    release_buffer(fd,&capture);release_buffer(fd,&b);release_buffer(fd,&a);
    if(conn)drmModeFreeConnector(conn);
    drmModeFreeResources(r);close(fd);
    if(!rc)puts("VKMS_SCANOUT_PASS");
    return rc;
}
