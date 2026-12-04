#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include "mi_sys.h"
#include "mi_venc.h"
#define W 640
#define H 480
static int lfd;
static void L(const char*fmt,...){char b[256];va_list a;va_start(a,fmt);int n=vsnprintf(b,sizeof b,fmt,a);va_end(a);write(lfd,b,n);fsync(lfd);write(1,b,n);}
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(int argc,char**argv){
    int stage = argc>1 ? atoi(argv[1]) : 1, n = argc>2 ? atoi(argv[2]) : 1, i; MI_S32 r; MI_U32 dev=0;
    lfd=open("/mnt/SDCARD/js_log.txt",O_WRONLY|O_CREAT|O_APPEND,0644);
    L("\n== stage %d n %d\n",stage,n);
    L("-> MI_SYS_Init\n"); r=MI_SYS_Init(); L("<- %x\n",r);
    MI_VENC_ChnAttr_t a; memset(&a,0,sizeof a);
    a.stVeAttr.eType=E_MI_VENC_MODTYPE_JPEGE;
    a.stVeAttr.stAttrJpeg.u32MaxPicWidth=W; a.stVeAttr.stAttrJpeg.u32MaxPicHeight=H;
    a.stVeAttr.stAttrJpeg.u32PicWidth=W; a.stVeAttr.stAttrJpeg.u32PicHeight=H;
    a.stVeAttr.stAttrJpeg.bByFrame=1;
    a.stRcAttr.eRcMode=E_MI_VENC_RC_MODE_MJPEGFIXQP;
    a.stRcAttr.stAttrMjpegFixQp.u32SrcFrmRateNum=30; a.stRcAttr.stAttrMjpegFixQp.u32SrcFrmRateDen=1;
    a.stRcAttr.stAttrMjpegFixQp.u32Qfactor=50;
    L("-> CreateChn\n"); r=MI_VENC_CreateChn(0,&a); L("<- %x\n",r); if(r) goto out;
    L("-> GetChnDevid\n"); r=MI_VENC_GetChnDevid(0,&dev); L("<- %x dev=%u\n",r,dev);
    if(stage<2) goto destroy;
    L("-> StartRecvPic\n"); r=MI_VENC_StartRecvPic(0); L("<- %x\n",r); if(r) goto destroy;
    if(getenv("HOOK")){L("hook\n");system(getenv("HOOK"));}
    if(stage<3) goto stop;
    MI_SYS_ChnPort_t p={E_MI_MODULE_ID_VENC,dev,0,0};
    for(i=0;i<n;i++){
        MI_SYS_BufConf_t c; MI_SYS_BufInfo_t b; MI_SYS_BUF_HANDLE h; memset(&c,0,sizeof c); memset(&b,0,sizeof b);
        c.eBufType=E_MI_SYS_BUFDATA_FRAME; c.stFrameCfg.u16Width=W; c.stFrameCfg.u16Height=H;
        c.stFrameCfg.eFrameScanMode=E_MI_SYS_FRAME_SCAN_MODE_PROGRESSIVE; c.stFrameCfg.eFormat=E_MI_SYS_PIXEL_FRAME_YUV422_YUYV;
        if(i<2) L("-> GetBuf\n"); r=MI_SYS_ChnInputPortGetBuf(&p,&c,&b,&h,1000);
        if(i<2||r) L("<- %x vir=%p stride=%u size=%u\n",r,b.stFrameData.pVirAddr[0],b.stFrameData.u32Stride[0],b.stFrameData.u32BufSize); if(i<2) L("   layout=%d fmt=%d phy=%llx w=%u h=%u\n",(int)b.stFrameData.ePhylayoutType,(int)b.stFrameData.ePixelFormat,(unsigned long long)b.stFrameData.phyAddr[0],b.stFrameData.u16Width,b.stFrameData.u16Height); if(r)break;
        unsigned char*d=b.stFrameData.pVirAddr[0]; int st=b.stFrameData.u32Stride[0],x,y;
        for(y=0;y<H;y++) for(x=0;x<W;x++){ d[y*st+x*2]=(x+y+i*4)&255; d[y*st+x*2+1]=(x&1)?(y/2):(x/3); }
        if(stage<4){ L("-> PutBuf(drop)\n"); r=MI_SYS_ChnInputPortPutBuf(h,&b,1); L("<- %x\n",r); break; }
        double t0=now();
        if(i<2) L("-> PutBuf\n"); r=MI_SYS_ChnInputPortPutBuf(h,&b,0); if(i<2||r) L("<- %x\n",r); if(r)break;
        MI_VENC_Stream_t s; MI_VENC_Pack_t pk[2]; memset(&s,0,sizeof s); memset(pk,0,sizeof pk); s.pstPack=pk; s.u32PackCount=1;
        if(i<2) L("-> GetStream\n"); r=MI_VENC_GetStream(0,&s,2000); double t1=now();
        if(i<2||r) L("<- %x len=%u %.2f ms\n",r,pk[0].u32Len,t1-t0); if(r){ if(getenv("HOOK")){L("hook2\n");system(getenv("HOOK"));} if(getenv("HANG")){L("holding\n");for(;;)sleep(10);} break;}
        if(i==0){FILE*f=fopen("/mnt/SDCARD/js_out.jpg","wb"); if(f){fwrite(pk[0].pu8Addr,1,pk[0].u32Len,f);fclose(f);} }
        MI_VENC_ReleaseStream(0,&s);
        if(i==n-1) L("last frame %d len=%u %.2f ms\n",i,pk[0].u32Len,t1-t0);
    }
stop:
    L("-> StopRecvPic\n"); r=MI_VENC_StopRecvPic(0); L("<- %x\n",r);
destroy:
    L("-> DestroyChn\n"); r=MI_VENC_DestroyChn(0); L("<- %x\n",r);
out:
    L("-> MI_SYS_Exit\n"); MI_SYS_Exit(); L("end\n"); return 0;
}
