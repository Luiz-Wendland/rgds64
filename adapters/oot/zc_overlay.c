#define _POSIX_C_SOURCE 200809L
#include "zc_overlay.h"
#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* A tiny original 5x7 diagnostic font. No external library, game assets,
   or SDL renderer/second GL context. Rows are rendered into one independent
   512x384 RGBA8 texture, uploaded only on the 1 Hz sample boundary. */
static const unsigned char glyph[36][7]={
{14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
{14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
{7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
{17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
{17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
{14,17,17,15,1,1,14}};
static unsigned row(unsigned char ch,int y){
    if(ch>='A'&&ch<='Z')return glyph[ch-'A'][y];
    if(ch>='0'&&ch<='9')return glyph[26+ch-'0'][y];
    switch(ch){
        case ':':return y==2||y==5?4:0;
        case '.':return y==6?4:0;
        case '-':return y==3?14:0;
        case '/':return 1u<<(y*4/6);
        case '%':{static const unsigned a[]={25,25,2,4,8,19,19};return a[y];}
        case '+':return y==3?31:(y>=1&&y<=5?4:0);
        case '=':return y==2||y==4?31:0;
        case '?':{static const unsigned a[]={14,17,1,2,4,0,4};return a[y];}
        default:return 0;
    }
}
static void rect(ZcOverlay *h,int x,int y,int w,int height,unsigned color){
    for(int j=0;j<height;j++)for(int i=0;i<w;i++){
        int px=x+i,py=y+j;
        if(px<0||px>=ZC_HUD_W||py<0||py>=ZC_HUD_H)continue;
        unsigned char *p=h->pixels+4*((ZC_HUD_H-1-py)*ZC_HUD_W+px);
        p[0]=color>>16;p[1]=color>>8;p[2]=color;p[3]=255;
    }
}
static void line(ZcOverlay *h,int y,unsigned color,const char *fmt,...){
    char buf[80];va_list ap;va_start(ap,fmt);vsnprintf(buf,sizeof buf,fmt,ap);va_end(ap);
    int x=12;
    for(const unsigned char *p=(const unsigned char*)buf;*p&&x+10<ZC_HUD_W;p++,x+=12)
        for(int j=0;j<7;j++)for(int i=0;i<5;i++)
            if(row((unsigned char)toupper(*p),j)&(16u>>i))rect(h,x+2*i,y+2*j,2,2,color);
}
static int read_line(const char *path,char *buf,size_t n){
    FILE *f=fopen(path,"r");if(!f)return 0;
    int ok=fgets(buf,(int)n,f)!=NULL;fclose(f);return ok;
}
static long long read_num(const char *path){
    char b[128],*e;if(!read_line(path,b,sizeof b))return -1;
    long long v=strtoll(b,&e,10);return e==b||v<0?-1:v;
}
static int proc_ticks(pid_t pid,uint64_t *ticks,uint64_t *start){
    char path[64],buf[4096];snprintf(path,sizeof path,"/proc/%ld/stat",(long)pid);
    if(!read_line(path,buf,sizeof buf))return 0;
    char *p=strrchr(buf,')');if(!p||p[1]!=' ')return 0;
    p+=2;unsigned field=3;char *save=NULL;
    uint64_t u=0,s=0;
    for(char *word=strtok_r(p," ",&save);word;word=strtok_r(NULL," ",&save),field++){
        if(field==14)u=strtoull(word,NULL,10);
        if(field==15)s=strtoull(word,NULL,10);
        if(field==22){*start=strtoull(word,NULL,10);*ticks=u+s;return 1;}
    }
    return 0;
}
static double rss_mb(pid_t pid){
    char p[64],b[128];unsigned long long vm,res;
    snprintf(p,sizeof p,"/proc/%ld/statm",(long)pid);
    if(!read_line(p,b,sizeof b)||sscanf(b,"%llu %llu",&vm,&res)!=2)return -1;
    long page=sysconf(_SC_PAGESIZE);return page>0?(double)res*page/1048576.0:-1;
}
static void cpu_sample(ZcOverlay *h,uint64_t now,double *total,double *game,double *worker){
    ZcCpu v={.ns=now};char b[256];
    unsigned long long u,n,s,id,io,irq,soft,steal;
    if(read_line("/proc/stat",b,sizeof b)&&sscanf(b,"cpu %llu %llu %llu %llu %llu %llu %llu %llu",
        &u,&n,&s,&id,&io,&irq,&soft,&steal)==8){
        v.total=u+n+s+id+io+irq+soft+steal;v.idle=id+io;v.valid=1;
    }
    v.game_valid=proc_ticks(h->parent,&v.game,&v.game_start);
    v.worker_valid=proc_ticks(getpid(),&v.worker,&v.worker_start);
    *total=*game=*worker=-1;
    ZcCpu *p=&h->cpu;long hz=sysconf(_SC_CLK_TCK);
    if(p->valid&&v.valid&&v.total>p->total&&v.idle>=p->idle&&v.idle-p->idle<=v.total-p->total)
        *total=100.0*(1.0-(double)(v.idle-p->idle)/(v.total-p->total));
    if(hz>0&&now>p->ns&&p->ns){
        double factor=1e11/((double)(now-p->ns)*hz);
        if(p->game_valid&&v.game_valid&&v.game_start==p->game_start&&v.game>=p->game)*game=factor*(v.game-p->game);
        if(p->worker_valid&&v.worker_valid&&v.worker_start==p->worker_start&&v.worker>=p->worker)*worker=factor*(v.worker-p->worker);
    }
    *p=v;
}
static void gpu_discover(ZcOverlay *h){
    DIR *d=opendir("/sys/class/devfreq");if(!d)return;
    struct dirent *e;char p[512],b[256];
    while((e=readdir(d))){
        if(e->d_name[0]=='.')continue;
        snprintf(p,sizeof p,"/sys/class/devfreq/%s/name",e->d_name);
        int named=read_line(p,b,sizeof b);
        if(strstr(e->d_name,"gpu")||strstr(e->d_name,"mali")||
           (named&&(strstr(b,"gpu")||strstr(b,"mali")||strstr(b,"panfrost")))){
            snprintf(h->gpu_dir,sizeof h->gpu_dir,"/sys/class/devfreq/%s",e->d_name);break;
        }
    }
    closedir(d);
}
/* Some Panfrost kernels export per-client drm-engine-* nanoseconds in
   fdinfo instead of devfreq load. Deduplicate GEM clients; show the busiest
   individual engine, not a misleading sum or whole-GPU utilization. */
static int cmp_id(const void *a,const void *b){
    uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;
    return x<y?-1:x>y;
}
static int engine_ns(const char *line,const char *key,uint64_t *value){
    size_t n=strlen(key);
    if(strncmp(line,key,n))return 0;
    const char *p=line+n;while(isspace((unsigned char)*p))p++;
    if(!isdigit((unsigned char)*p))return 0;
    char *end;unsigned long long x=strtoull(p,&end,10);
    while(isspace((unsigned char)*end))end++;
    if(strncmp(end,"ns",2))return 0;
    end+=2;while(isspace((unsigned char)*end))end++;
    if(*end)return 0;
    *value=(uint64_t)x;return 1;
}
static double gpu_engines(ZcOverlay *h,uint64_t now){
    for(unsigned i=0;i<4;i++)h->engine_pct[i]=-1;
    DIR *d=opendir("/proc/self/fdinfo");if(!d)return -1;
    struct dirent *e;uint64_t sums[4]={0},seen[64];unsigned nseen=0,valid=0;
    while((e=readdir(d))){
        if(!isdigit((unsigned char)e->d_name[0]))continue;
        char path[128],b[256],driver[64]={0};uint64_t id=0,ns[4]={0};unsigned bits=0;
        int hasid=0;
        snprintf(path,sizeof path,"/proc/self/fdinfo/%.32s",e->d_name);
        FILE *f=fopen(path,"r");if(!f)continue;
        while(fgets(b,sizeof b,f)){
            unsigned long long x;
            if(sscanf(b,"drm-driver: %63s",driver)==1)continue;
            if(sscanf(b,"drm-client-id: %llu",&x)==1){id=x;hasid=1;continue;}
            if(engine_ns(b,"drm-engine-fragment:",&ns[0]))bits|=1;
            else if(engine_ns(b,"drm-engine-vertex-tiler:",&ns[1]))bits|=2;
            else if(engine_ns(b,"drm-engine-compute:",&ns[2]))bits|=4;
            else if(engine_ns(b,"drm-engine-vertex:",&ns[3]))bits|=8;
        }
        fclose(f);if(strcmp(driver,"panfrost")||!hasid||!bits||nseen==64)continue;
        int dup=0;for(unsigned i=0;i<nseen;i++)if(seen[i]==id)dup=1;
        if(dup)continue;seen[nseen++]=id;valid|=bits;
        for(unsigned i=0;i<4;i++)if(bits&(1u<<i))sums[i]+=ns[i];
    }
    closedir(d);double busiest=-1;
    qsort(seen,nseen,sizeof seen[0],cmp_id);
    /* Zero counters on an unprofiled kernel are not evidence of idle.
     * Do not compute deltas across client replacement or counter resets. */
    int confirmed=h->panfrost.active;
    for(unsigned i=0;i<4;i++)if(sums[i])confirmed=1;
    if(confirmed&&h->engine_sample_ns&&now>h->engine_sample_ns&&valid==h->engine_valid&&
       nseen==h->engine_clients&&!memcmp(seen,h->engine_ids,nseen*sizeof seen[0])){
        for(unsigned i=0;i<4;i++)if((valid&(1u<<i))&&sums[i]>=h->engine_ns[i]){
            double v=100.0*(sums[i]-h->engine_ns[i])/(now-h->engine_sample_ns);
            if(v<=100.5){h->engine_pct[i]=v>100?100:v;if(h->engine_pct[i]>busiest)busiest=h->engine_pct[i];}
        }
    }
    h->engine_sample_ns=now;h->engine_valid=valid;h->engine_clients=nseen;
    memcpy(h->engine_ids,seen,nseen*sizeof seen[0]);memcpy(h->engine_ns,sums,sizeof sums);
    return busiest;
}
static void gpu_sample(ZcOverlay *h,uint64_t now,double *load,double *mhz){
    *load=*mhz=-1;h->gpu_source=0;
    for(unsigned i=0;i<4;i++)h->engine_pct[i]=-1;
    if(!h->gpu_dir[0])gpu_discover(h);
    if(!h->gpu_dir[0]){*load=gpu_engines(h,now);h->gpu_source=*load>=0?2:0;return;}
    char p[640],b[128];
    snprintf(p,sizeof p,"%s/cur_freq",h->gpu_dir);long long hz=read_num(p);
    if(hz>=0)*mhz=hz/1e6;
    snprintf(p,sizeof p,"%s/load",h->gpu_dir);
    if(read_line(p,b,sizeof b)){
        /* Rockchip's explicit load format is e.g. "42@800000000Hz".
           Plain 0..100 is also accepted. Never infer load from frequency. */
        char *e;double v=strtod(b,&e);
        if(e!=b&&v>=0&&v<=100){
            while(isspace((unsigned char)*e))e++;
            if(!*e||*e=='@'||*e=='%'){*load=v;h->gpu_source=1;}
        }
    }
    if(*load<0){*load=gpu_engines(h,now);h->gpu_source=*load>=0?2:0;}
}
static double mem_used(void){
    FILE *f=fopen("/proc/meminfo","r");if(!f)return -1;
    char b[256];unsigned long long total=0,available=0;int got=0;
    while(fgets(b,sizeof b,f)){
        if(sscanf(b,"MemTotal: %llu kB",&total)==1)got|=1;
        if(sscanf(b,"MemAvailable: %llu kB",&available)==1)got|=2;
        if(got==3)break;
    }
    fclose(f);return got==3&&total&&available<=total?100.0*(total-available)/total:-1;
}
static double cpu_mhz(void){
    long long max=-1;
    for(int i=0;i<16;i++){
        char p[128];snprintf(p,sizeof p,"/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq",i);
        long long v=read_num(p);if(v>max)max=v;
    }
    return max>=0?max/1000.0:-1;
}
static double cpu_temp(void){
    for(int i=0;i<16;i++){
        char p[128],b[128];snprintf(p,sizeof p,"/sys/class/thermal/thermal_zone%d/type",i);
        if(read_line(p,b,sizeof b)&&(strstr(b,"cpu")||strstr(b,"soc"))){
            snprintf(p,sizeof p,"/sys/class/thermal/thermal_zone%d/temp",i);
            long long v=read_num(p);if(v>0&&v<150000)return v/1000.0;
        }
    }
    return -1;
}
static const char *num(char b[24],double v,const char *suffix){
    if(v<0)snprintf(b,24,"N/A");else snprintf(b,24,"%.1f%s",v,suffix);
    return b;
}
static double mean(const rg64_timing *t){return t&&t->n?(double)t->sum/t->n/1e6:-1;}
void zc_overlay_init(ZcOverlay *h,int enabled){
    h->enabled=enabled;h->parent=getppid();
    if(enabled){h->pixels=malloc(ZC_HUD_W*ZC_HUD_H*4u);if(!h->pixels)h->disabled=1;}
    const char *profile=getenv("RG64_ZC_PANFROST_PROFILE");
    if(enabled&&!h->disabled&&profile&&!strcmp(profile,"1")){
        int ok=rg64_panfrost_profile_discover(&h->panfrost);
        fprintf(stderr,"[zc-gpu] panfrost_profiling=%s changed=%d\n",
                ok?"enabled":"unavailable",h->panfrost.changed);
    }
}
void zc_overlay_close(ZcOverlay *h){
    if(!rg64_panfrost_profile_close(&h->panfrost))
        fprintf(stderr,"[zc-gpu] profiling restoration failed: %s\n",h->panfrost.path);
    free(h->pixels);h->pixels=NULL;
    free(h->menu_pixels);h->menu_pixels=NULL;
}
int zc_overlay_menu(ZcOverlay *h,rg64 *r,uint32_t ui,int w,int height){
    if(!(ui&RG64_ZC_UI_OPEN))return 1;
    if(!h->menu_pixels)h->menu_pixels=malloc(ZC_HUD_W*ZC_HUD_H*4u);
    if(!h->menu_color)h->menu_color=rg64_color_create(r,ZC_HUD_W,ZC_HUD_H);
    if(!h->menu_pixels||!h->menu_color)return 0;
    if(!h->menu_valid||ui!=h->menu_state){
        unsigned char *save=h->pixels;h->pixels=h->menu_pixels;
        int fps=(ui&RG64_ZC_UI_MODE_MASK)==2?60:(ui&RG64_ZC_UI_MODE_MASK)==1?30:20;
        int exit_row=!!(ui&RG64_ZC_UI_EXIT_ROW);
        rect(h,0,0,ZC_HUD_W,ZC_HUD_H,0x101820);
        rect(h,0,0,ZC_HUD_W,52,0x1e3542);
        line(h,18,0x9ee5db,"OCARINA OF TIME / OPTIONS");
        rect(h,8,75,496,50,exit_row?0x17252e:0x355763);
        line(h,93,0xffffff,"FPS TARGET: %d",fps);
        line(h,144,0xc3d1d8,"20 ORIGINAL / 30 OR 60 INTERP.");
        line(h,168,0xc3d1d8,"GAME SPEED UNCHANGED");
        line(h,192,0xe8b86d,"TARGET - NOT GUARANTEED FPS");
        rect(h,8,229,496,50,exit_row?0x68452d:0x17252e);
        line(h,247,0xffffff,(ui&RG64_ZC_UI_CONFIRM)?"PRESS A AGAIN TO QUIT":"QUIT GAME");
        line(h,306,0xc3d1d8,"UP/DOWN SELECT  LEFT/RIGHT FPS");
        line(h,330,0xc3d1d8,"A CHANGE/CONFIRM  B BACK");
        line(h,354,0x9ee5db,"F+START OR START CLOSES MENU");
        h->pixels=save;
        if(!rg64_color_upload(r,h->menu_color,h->menu_pixels,ZC_HUD_W*ZC_HUD_H*4u))return 0;
        h->menu_valid=1;h->menu_state=ui;
    }
    /* Center the compact settings panel on the top screen. */
    int dw=w*4/5,dh=height*4/5;
    if((int64_t)dw*ZC_HUD_H>(int64_t)dh*ZC_HUD_W)dw=dh*ZC_HUD_W/ZC_HUD_H;
    else dh=dw*ZC_HUD_H/ZC_HUD_W;
    return dw>0&&dh>0&&rg64_present_layer(r,h->menu_color,(w-dw)/2,(height-dh)/2,dw,dh,0);
}
int zc_overlay_draw(ZcOverlay *h,rg64 *r,const rg64_zc_control *c,const ZcHudStats *s,
                    int w,int y,int height,uint64_t now){
    if(!h->enabled||h->disabled||w<1||height<1)return 1;
    if(!h->color)h->color=rg64_color_create(r,ZC_HUD_W,ZC_HUD_H);
    if(!h->color){h->disabled=1;return 1;}
    if(now>=h->next_ns){
        h->next_ns=now+1000000000ull;
        rg64_stats rs={0};if(!rg64_get_stats(r,&rs))return 0;
        uint64_t copy=(uint64_t)__atomic_load_n(&c->static_copied_kib,__ATOMIC_RELAXED);
        uint64_t scan=(uint64_t)__atomic_load_n(&c->static_scanned_kib,__ATOMIC_RELAXED);
        uint32_t shared=__atomic_load_n(&c->static_shared_kib,__ATOMIC_RELAXED);
        double sec=h->prev_ns&&now>h->prev_ns?(now-h->prev_ns)/1e9:0;
        double fps=sec?(s->presents-h->last_presents)/sec:-1;
        double tps=sec?(s->tasks-h->last_tasks)/sec:-1;
        double reads=sec?(rs.readbacks-h->last_reads)/sec:-1;
        double queries=sec?(s->queries-h->last_queries)/sec:-1;
        double copied=sec&&copy>=h->last_copy?(copy-h->last_copy)/1024.0/sec:-1;
        double cpu,game,worker,gpu,gpu_freq;
        cpu_sample(h,now,&cpu,&game,&worker);gpu_sample(h,now,&gpu,&gpu_freq);
        double gm=rss_mb(h->parent),wm=rss_mb(getpid()),ram=mem_used(),freq=cpu_mhz(),temp=cpu_temp();
        char a[24],b[24];
        rect(h,0,0,ZC_HUD_W,ZC_HUD_H,0x101820);
        rect(h,0,0,ZC_HUD_W,32,0x1e3542);
        line(h,9,0x9ee5db,"RGDS64  LIVE DIAGNOSTICS");
        line(h,43,0xffffff,"PRESENT/S %s  TASK/S %s",num(a,fps,""),num(b,tps,""));
        line(h,65,0xc3d1d8,"HOST TASK %s  P95 %s MS",num(a,mean(s->task),""),num(b,s->task->n?rg64_quantile(s->task,95):-1,""));
        line(h,85,0xc3d1d8,"DEPTH %s  SWAP %s MS",num(a,mean(s->depth),""),num(b,mean(s->swap),""));
        rect(h,12,106,488,1,0x45606a);
        line(h,117,0x9ee5db,"CPU %s  GPU%s %s",num(a,cpu,"%"),h->gpu_source==2?" ENG":"",num(b,gpu,"%"));
        line(h,138,0xc3d1d8,"GAME CPU %s  WORKER %s",num(a,game,"%"),num(b,worker,"%"));
        line(h,158,0xc3d1d8,"CPU MAX %s  GPU %s MHZ",num(a,freq,""),num(b,gpu_freq,""));
        line(h,178,0xc3d1d8,"CPU TEMP %s C  RAM %s",num(a,temp,""),num(b,ram,"%"));
        line(h,198,0xc3d1d8,"RSS GAME %s  GPU PROC %s MIB",num(a,gm,""),num(b,wm,""));
        rect(h,12,220,488,1,0x45606a);
        line(h,231,0x9ee5db,"READ/S %s  Z QUERY/S %s",num(a,reads,""),num(b,queries,""));
        line(h,251,0xc3d1d8,"Z BATCH %u  FAR %llu",s->batches,(unsigned long long)s->known_far);
        line(h,271,0xc3d1d8,"STATIC %s MIB/S  SHARE %u MIB",num(a,copied,""),shared/1024);
        line(h,291,0xc3d1d8,"FI %u  DROP %u  MENU %u",s->fi_presents,s->fi_dropped,s->menu_swaps);
        line(h,311,0xc3d1d8,"CAP READ %llu  VI DEFER %llu",(unsigned long long)s->diagnostic_reads,(unsigned long long)s->vi_deferred);
        line(h,331,0xc3d1d8,"PRESENT P95 %s MS  VS %d",num(a,s->frame&&s->frame->n?rg64_quantile(s->frame,95):-1,""),s->swap_interval);
        line(h,355,0xe8b86d,"HOST SWAPS ONLY / PROC 100%=1 CORE");
        fprintf(stderr,"[zc-hud] ns=%llu tasks=%u presents=%u present_s=%.3f task_s=%.3f cpu_pct=%.2f game_cpu_pct=%.2f worker_cpu_pct=%.2f gpu_pct=%.2f gpu_source=%s gpu_mhz=%.1f cpu_max_mhz=%.1f cpu_temp_c=%.1f ram_pct=%.2f game_rss_mib=%.2f worker_rss_mib=%.2f readbacks=%llu depth_queries=%u depth_batches=%u known_far=%llu cache_hits=%llu static_copied_kib=%llu static_scanned_kib=%llu static_shared_kib=%u diagnostic_reads=%llu task_mean_ms=%.3f task_p95_ms=%.2f depth_mean_ms=%.3f swap_mean_ms=%.3f\n",
            (unsigned long long)now,s->tasks,s->presents,fps,tps,cpu,game,worker,gpu,h->gpu_source==1?"devfreq":h->gpu_source==2?"client_engine_max":"unavailable",gpu_freq,freq,temp,ram,gm,wm,
            (unsigned long long)rs.readbacks,s->queries,s->batches,(unsigned long long)s->known_far,(unsigned long long)s->cache_hits,
            (unsigned long long)copy,(unsigned long long)scan,shared,(unsigned long long)s->diagnostic_reads,
            mean(s->task),s->task->n?rg64_quantile(s->task,95):-1,mean(s->depth),mean(s->swap));
        fprintf(stderr,"[zc-gpu] ns=%llu fragment_pct=%.2f vertex_tiler_pct=%.2f compute_pct=%.2f vertex_pct=%.2f profile_active=%d\n",
                (unsigned long long)now,h->engine_pct[0],h->engine_pct[1],h->engine_pct[2],h->engine_pct[3],h->panfrost.active);
        h->prev_ns=now;h->last_tasks=s->tasks;h->last_presents=s->presents;
        h->last_draws=rs.draw_calls;h->last_reads=rs.readbacks;h->last_queries=s->queries;h->last_copy=copy;
        if(!rg64_color_upload(r,h->color,h->pixels,ZC_HUD_W*ZC_HUD_H*4u))return 0;
    }
    /* Aspect-fit the overlay into the lower panel. No changes to the top
       panel, no game framebuffer readback and no second display owner. */
    int dw=w,dh=height;
    if((int64_t)w*ZC_HUD_H>(int64_t)height*ZC_HUD_W)dw=height*ZC_HUD_W/ZC_HUD_H;
    else dh=w*ZC_HUD_H/ZC_HUD_W;
    return rg64_present_layer(r,h->color,(w-dw)/2,y+(height-dh)/2,dw,dh,0);
}
