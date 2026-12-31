/* Runs the helper's real compute shader on synthetic depth; compares motion with projecting the same world points. */
#define LF_NO_MAIN
#include "dlss_helper.cpp"
#include "camera.h"
bool lf_reproject(const float *, const float *, const float *, float *, float *, float *);
static ID3D11Texture2D *rt(DXGI_FORMAT f, UINT w, UINT h, const void *data, UINT pitch) {
    D3D11_TEXTURE2D_DESC d = {}; d.Width=w; d.Height=h; d.MipLevels=d.ArraySize=1; d.Format=f; d.SampleDesc.Count=1; d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
    D3D11_SUBRESOURCE_DATA s={data,pitch,0}; ID3D11Texture2D *t=nullptr; dev->CreateTexture2D(&d, data?&s:nullptr,&t); return t; }
static unsigned short half(float v){ int e; float m=frexpf(v,&e); return v<=0?0:(unsigned short)(((e+14)<<10)|(int)((m*2-1)*1024+0.5f)); }
static float unhalf(unsigned short h){ int e=(h>>10)&31; float m=(h&1023)/1024.f; float v=e?ldexpf(1+m,e-15):ldexpf(m,-14); return h&0x8000?-v:v; }
int main(int argc,char**){
    static LfShared s; g=&s; mock=true; const UINT W=320,H=180; s.width=W; s.height=H; s.magic=LF_MAGIC; s.sync=argc>1; for(int k=0;k<0;k++);
    if(!initDevice()){ printf("FAIL init: %s\n", s.message); return 1; }
    static unsigned short px[H][W][4]; static float depth[H][W]; static unsigned col[H][W];
    for(UINT y=0;y<H;y++)for(UINT x=0;x<W;x++){ float w=60.f+(x*37+y*91)%4000; px[y][x][3]=half(w/256); depth[y][x]=unhalf(px[y][x][3])*256; col[y][x]=0xFF000000|x<<16|y; }
    tColor=rt(DXGI_FORMAT_B8G8R8A8_UNORM,W,H,col,W*4); tDepth=rt(DXGI_FORMAT_R16G16B16A16_FLOAT,W,H,px,W*8); tOut=rt(DXGI_FORMAT_B8G8R8A8_UNORM,W,H,nullptr,0);
    if(!makeTexture(DXGI_FORMAT_R16G16_FLOAT,&tMv)||!makeTexture(DXGI_FORMAT_R32_FLOAT,&tZ)){printf("FAIL tex %s\n",s.message);return 1;}
    dev->CreateShaderResourceView(tColor,0,&sColor);dev->CreateShaderResourceView(tDepth,0,&sDepth);dev->CreateShaderResourceView(tMv,0,&sMv);dev->CreateShaderResourceView(tZ,0,&sZ);
    dev->CreateUnorderedAccessView(tMv,0,&uMv);dev->CreateUnorderedAccessView(tZ,0,&uZ);dev->CreateRenderTargetView(tOut,0,&rOut);
    struct {const char*n; double dx,dy,dz,yaw;} cases[]={{"still",0,0,0,0},{"turn",0,0,0,0.01},{"walk",4,0,0,0},{"strafe+turn",0,3,1,-0.02}};
    int bad=0;
    for(auto &c:cases){
        float cur[16],prev[16]; double P[3]={52340,-31877,1410}, A=(double)W/H;
        camera(cur,0,0,0,0.7,A); camera(prev,0,0,0,0.7-c.yaw,A); float move[3]; double q0[3]={c.dx,c.dy,c.dz}; for(int i=0;i<3;i++) move[i]=(float)-(P[i]-q0[i])-(float)-P[i];
        if(!lf_reproject(cur,prev,move,s.reproject,&s.zA,&s.zB)){printf("FAIL reproject\n");return 1;}
        if(!frame()){printf("FAIL frame: %s\n",s.message);return 1;}
        D3D11_TEXTURE2D_DESC d; tMv->GetDesc(&d); d.BindFlags=0; d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; ID3D11Texture2D *st; dev->CreateTexture2D(&d,0,&st); ctx->CopyResource(st,tMv);
        D3D11_MAPPED_SUBRESOURCE m; ctx->Map(st,0,D3D11_MAP_READ,0,&m);
        double worst=0,big=0; double cy=cos(0.7),sy=sin(0.7),f=1.3,q=0.7-c.yaw,cp=cos(q),sp=sin(q);
        for(UINT y=0;y<H;y+=3)for(UINT x=0;x<W;x+=3){
            double w=depth[y][x],nx=(x+.5)/W*2-1,ny=1-(y+.5)/H*2, rr=nx*w/f, uu=ny*w/(f*A);
            double X=cy*w-sy*rr+c.dx, Y=sy*w+cy*rr+c.dy, Z=uu+c.dz;               /* relative to previous camera */
            double w2=cp*X+sp*Y, r2=-sp*X+cp*Y; if(w2<1)continue;
            double ex=(r2*f/w2-nx)*.5*W, ey=-(Z*f*A/w2-ny)*.5*H;
            unsigned short *t=(unsigned short*)((char*)m.pData+y*m.RowPitch)+x*2; double e=fmax(fabs(unhalf(t[0])-ex),fabs(unhalf(t[1])-ey));
            if(e>worst)worst=e; if(fabs(ex)>big)big=fabs(ex); }
        ctx->Unmap(st,0); st->Release(); bool ok=worst<0.1 && (c.yaw||c.dx||big<0.001); bad+=!ok;
        printf("%s %-12s largest motion %.2f px, worst error %.4f px\n",ok?"PASS":"FAIL",c.n,big,worst);
    }
    D3D11_TEXTURE2D_DESC d; tOut->GetDesc(&d); d.BindFlags=0; d.Usage=D3D11_USAGE_STAGING; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ; ID3D11Texture2D *st; dev->CreateTexture2D(&d,0,&st); ctx->CopyResource(st,tOut);
    D3D11_MAPPED_SUBRESOURCE m; ctx->Map(st,0,D3D11_MAP_READ,0,&m); int diff=0; for(UINT y=0;y<H;y++)for(UINT x=0;x<W;x++) diff+=((unsigned*)((char*)m.pData+y*m.RowPitch))[x]!=col[y][x];
    printf("%s output copy: %d of %u pixels differ\n",diff?"FAIL":"PASS",diff,W*H); for(int k=0;k<12;k++){frame();Sleep(5);} printf("%s sync %d, GPU timer %.3f ms\n",s.gpuMs>0?"PASS":"FAIL",s.sync,s.gpuMs); return bad||diff;
}
