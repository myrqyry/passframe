/* Diagnostic only: DRM writeback into CPU-readable fixture buffers. */
#pragma once
#include <poll.h>
#include <time.h>
static uint32_t property_id(int fd,uint32_t object,uint32_t type,const char *name,uint64_t *value)
{
    drmModeObjectProperties *props=drmModeObjectGetProperties(fd,object,type);
    if(!props)return 0;
    uint32_t result=0;
    for(uint32_t i=0;i<props->count_props;i++){
        drmModePropertyRes *p=drmModeGetProperty(fd,props->props[i]);
        if(!p)continue;
        if(!strcmp(p->name,name)){
            result=p->prop_id;
            if(value)*value=props->prop_values[i];
        }
        drmModeFreeProperty(p);
        if(result)break;
    }
    drmModeFreeObjectProperties(props);
    return result;
}
struct writeback {
    uint32_t connector,crtc_prop,fb_prop,fence_prop;
};
static int setup_writeback(int fd,uint32_t crtc,struct writeback *w)
{
    if(drmSetClientCap(fd,DRM_CLIENT_CAP_ATOMIC,1) ||
       drmSetClientCap(fd,DRM_CLIENT_CAP_WRITEBACK_CONNECTORS,1)){perror("writeback caps");return -1;}
    drmModeRes *r=drmModeGetResources(fd);
    if(!r)return -1;
    int result=-1;
    for(int i=0;i<r->count_connectors;i++){
        drmModeConnector *c=drmModeGetConnector(fd,r->connectors[i]);
        if(!c)continue;
        uint32_t id=c->connector_id;
        int usable=0;
        if(c->connector_type==DRM_MODE_CONNECTOR_WRITEBACK){
            for(int j=0;j<c->count_encoders;j++){
                drmModeEncoder *e=drmModeGetEncoder(fd,c->encoders[j]);
                if(!e)continue;
                for(int k=0;k<r->count_crtcs && k<32;k++)
                    if(r->crtcs[k]==crtc && (e->possible_crtcs&(1u<<k)))usable=1;
                drmModeFreeEncoder(e);
            }
        }
        drmModeFreeConnector(c);
        if(!usable)continue;
        uint64_t formats=0;
        if(!property_id(fd,id,DRM_MODE_OBJECT_CONNECTOR,"WRITEBACK_PIXEL_FORMATS",&formats) || !formats || formats>UINT32_MAX)continue;
        drmModePropertyBlobRes *blob=drmModeGetPropertyBlob(fd,(uint32_t)formats);
        int supported=0;
        if(blob){
            const uint32_t *f=blob->data;
            for(uint32_t j=0;j<blob->length/sizeof(*f);j++)if(f[j]==DRM_FORMAT_XRGB8888)supported=1;
            drmModeFreePropertyBlob(blob);
        }
        if(!supported)continue;
        *w=(struct writeback){.connector=id,
            .crtc_prop=property_id(fd,id,DRM_MODE_OBJECT_CONNECTOR,"CRTC_ID",NULL),
            .fb_prop=property_id(fd,id,DRM_MODE_OBJECT_CONNECTOR,"WRITEBACK_FB_ID",NULL),
            .fence_prop=property_id(fd,id,DRM_MODE_OBJECT_CONNECTOR,"WRITEBACK_OUT_FENCE_PTR",NULL)};
        if(w->crtc_prop && w->fb_prop && w->fence_prop){result=0;break;}
    }
    drmModeFreeResources(r);
    if(!result)printf("VKMS_WRITEBACK connector=%u format=XRGB8888\n",w->connector);
    return result;
}
static int capture_writeback(int fd,const struct writeback *w,uint32_t crtc,struct buffer *dst)
{
    // Poison the destination to distinguish actual output from an unwritten buffer.
    memset(dst->map,0x5a,dst->create.size);
    drmModeAtomicReq *req=drmModeAtomicAlloc();
    if(!req)return -1;
    int32_t fence=-1;
    int rc=-1;
    if(drmModeAtomicAddProperty(req,w->connector,w->crtc_prop,crtc)<0 ||
       drmModeAtomicAddProperty(req,w->connector,w->fb_prop,dst->fb)<0 ||
       drmModeAtomicAddProperty(req,w->connector,w->fence_prop,(uint64_t)(uintptr_t)&fence)<0)goto done;
    if(drmModeAtomicCommit(fd,req,DRM_MODE_ATOMIC_ALLOW_MODESET|DRM_MODE_ATOMIC_NONBLOCK,NULL)){
        perror("writeback commit");goto done;
    }
    if(fence<0){fprintf(stderr,"Missing writeback fence\n");goto done;}
    struct pollfd p={.fd=fence,.events=POLLIN};
    if(poll(&p,1,2000)!=1 || !(p.revents&POLLIN) || (p.revents&(POLLERR|POLLHUP|POLLNVAL))){
        fprintf(stderr,"Writeback fence failed or timed out: %x\n",p.revents);goto done;
    }
    rc=0;
done:
    if(fence>=0)close(fence);
    drmModeAtomicFree(req);
    return rc;
}
static size_t mismatched_pixels(const struct buffer *dst,uint32_t width,uint32_t height,uint32_t color)
{
    size_t mismatches=0;
    for(uint32_t y=0;y<height;y++){
        const uint32_t *row=(const uint32_t*)((const char*)dst->map+y*dst->create.pitch);
        for(uint32_t x=0;x<width;x++){
            uint32_t expected=color^(((x/64+y/64)&1)?0x00303030:0);
            if((row[x]&0x00ffffff)!=expected)mismatches++;
        }
    }
    return mismatches;
}
static int detach_writeback(int fd,const struct writeback *w)
{
    drmModeAtomicReq *req=drmModeAtomicAlloc();
    if(!req)return -1;
    int rc=-1;
    if(drmModeAtomicAddProperty(req,w->connector,w->crtc_prop,0)>=0)
        rc=drmModeAtomicCommit(fd,req,DRM_MODE_ATOMIC_ALLOW_MODESET,NULL);
    drmModeAtomicFree(req);
    return rc;
}
