/* The shader records a start deletes (pso_recipe_maintain), see recipe_prune.py. */
#include "backend_whole.h"

static char s_dir[400];
static u64 now_ft(void){FILETIME t;GetSystemTimeAsFileTime(&t);return pso_filetime(t);}
static void put(const char* pattern,u64 hash,double days_ago){
    char path[600];snprintf(path,sizeof path,pattern,s_dir,(unsigned long long)hash);
    FILE* f=fopen(path,"wb");CHECK(f);fputs("x",f);fclose(f);
    u64 t=now_ft()-(u64)(days_ago*(double)PSO_DAY);FILETIME ft={(DWORD)t,(DWORD)(t>>32)};
    HANDLE h=CreateFileA(path,FILE_WRITE_ATTRIBUTES,0,NULL,OPEN_EXISTING,0,NULL);CHECK(h!=INVALID_HANDLE_VALUE);
    CHECK(SetFileTime(h,NULL,NULL,&ft));CloseHandle(h);
}
static void days(int count,int step,int first_ago){   /* `count` days of play, the last one `first_ago` days back */
    char path[600];snprintf(path,sizeof path,"%s/play-days-v1.txt",s_dir);
    FILE* f=fopen(path,"w");CHECK(f);u32 today=(u32)(now_ft()/PSO_DAY);
    for(int i=count-1;i>=0;i--)fprintf(f,"%u\n",today-(u32)(first_ago+i*step));
    fclose(f);
}
static u32 files(const char* pattern){
    char p[600];snprintf(p,sizeof p,"%s/%s",s_dir,pattern);WIN32_FIND_DATAA fd;HANDLE h=FindFirstFileA(p,&fd);
    if(h==INVALID_HANDLE_VALUE)return 0;u32 n=0;do n++;while(FindNextFileA(h,&fd));FindClose(h);return n;
}
static u32 lines(const char* name){
    char p[600],l[64];snprintf(p,sizeof p,"%s/%s",s_dir,name);FILE* f=fopen(p,"r");if(!f)return 0;
    u32 n=0;while(fgets(l,sizeof l,f))n++;fclose(f);return n;
}
int main(int c,char** v){
    CHECK(c==4);snprintf(s_dir,sizeof s_dir,"%s",v[1]);const char* what=v[2];const int old=atoi(v[3]);
    char race[500],menu[500];snprintf(race,sizeof race,"%s/race-v1.txt",s_dir);snprintf(menu,sizeof menu,"%s/menu-v1.txt",s_dir);
    if(strcmp(what,"again")){
        FILE* r=fopen(race,"w");FILE* m=fopen(menu,"w");CHECK(r&&m);
        for(int i=1;i<=old;i++){put("%s/pso_%016llx.recipe",i,30);put("%s/code_%016llx.dxbc",i,30);fprintf(i&1?r:m,"%016x\n",i);}
        for(int i=1;i<=10;i++){put("%s/pso_%016llx.recipe",100000+i,0);put("%s/code_%016llx.dxbc",100000+i,0);fprintf(r,"%016x\n",100000+i);}
        fclose(r);fclose(m);
        if(!strcmp(what,"break"))days(5,1,30);         /* played for 5 days a month ago, and yesterday */
        if(!strcmp(what,"many"))days(20,1,1);          /* played on each of the last 20 days */
        if(!strcmp(what,"wrongclock"))days(40,1,-60);  /* days in the future do not count */
    }
    const ULONGLONG t0=GetTickCount64();
    pso_recipe_maintain(s_dir,race,menu);
    printf("%u %u %u %u %u %llu\n",files("pso_*.recipe"),files("code_*.dxbc"),lines("race-v1.txt"),lines("menu-v1.txt"),lines("play-days-v1.txt"),
           (unsigned long long)(GetTickCount64()-t0));
    /* A day is counted once, however often the game starts. */
    if(!strcmp(what,"break")&&!getenv("RSX_PSO_RECIPE_PLAY_DAYS")){pso_recipe_maintain(s_dir,race,menu);CHECK(lines("play-days-v1.txt")==6);}
    return 0;
}
