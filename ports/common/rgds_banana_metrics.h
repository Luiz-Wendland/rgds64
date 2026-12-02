#ifndef RGDS_BANANA_METRICS_H
#define RGDS_BANANA_METRICS_H
#include <glob.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
/* Read the paths used by BananaOS v0.5.3.6's clock and stress-test tools.
 * The launcher owns governors. This collector never changes them. */
typedef struct {
    long cpu_khz,gpu_hz,temp_mc,cpu_min_khz,cpu_max_khz;
    char cpu_governor[32],gpu_governor[32];
} RgdsBananaMetrics;
static inline int rgds_metric_token(const char *path,char *out,size_t n){
    FILE *f=fopen(path,"r");
    if(!f){snprintf(out,n,"N/D");return 0;}
    char line[128];int ok=fgets(line,sizeof line,f)!=NULL;fclose(f);
    if(ok){
        line[strcspn(line,"\r\n")]=0;
        size_t len=strlen(line);
        if(!len||len>=n)ok=0;
        else for(size_t i=0;i<len;i++){
            unsigned char ch=(unsigned char)line[i];
            if(ch<=32||ch>=127||ch=='='){ok=0;break;}
        }
    }
    snprintf(out,n,"%s",ok?line:"N/D");return ok;
}
static inline long rgds_metric_number(const char *path){
    char s[32],*end;
    if(!rgds_metric_token(path,s,sizeof s))return -1;
    errno=0;long v=strtol(s,&end,10);
    return errno||*end||v<0?-1:v;
}
static inline void rgds_banana_gpu_path(char *path,size_t n){
    glob_t g={0};path[0]=0;
    if(!glob("/sys/class/devfreq/*.gpu",0,NULL,&g)&&g.gl_pathc==1&&strlen(g.gl_pathv[0])<n)
        memcpy(path,g.gl_pathv[0],strlen(g.gl_pathv[0])+1);
    globfree(&g);
}
static inline RgdsBananaMetrics rgds_banana_sample(const char *gpu){
    const char *cpu="/sys/devices/system/cpu/cpufreq/policy0/";
    char path[512];RgdsBananaMetrics s={.gpu_hz=-1};
    snprintf(path,sizeof path,"%sscaling_cur_freq",cpu);s.cpu_khz=rgds_metric_number(path);
    snprintf(path,sizeof path,"%sscaling_min_freq",cpu);s.cpu_min_khz=rgds_metric_number(path);
    snprintf(path,sizeof path,"%sscaling_max_freq",cpu);s.cpu_max_khz=rgds_metric_number(path);
    snprintf(path,sizeof path,"%sscaling_governor",cpu);rgds_metric_token(path,s.cpu_governor,sizeof s.cpu_governor);
    s.temp_mc=rgds_metric_number("/sys/class/thermal/thermal_zone0/temp");
    strcpy(s.gpu_governor,"N/D");
    if(*gpu&&strlen(gpu)+16<sizeof path){
        snprintf(path,sizeof path,"%s/cur_freq",gpu);s.gpu_hz=rgds_metric_number(path);
        snprintf(path,sizeof path,"%s/governor",gpu);rgds_metric_token(path,s.gpu_governor,sizeof s.gpu_governor);
    }
    return s;
}
#endif
