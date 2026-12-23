#include <dirent.h>
#include <zlib.h>
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
extern char g_game_dir[1024];
static uint32_t rd16le(const uint8_t*p){return p[0]|p[1]<<8;}
static uint32_t rd32le(const uint8_t*p){return p[0]|p[1]<<8|p[2]<<16|(uint32_t)p[3]<<24;}
static uint8_t* iwd_read(const char*want,uint32_t*outlen){
 char dir[1200];snprintf(dir,sizeof dir,"%s/main",g_game_dir);
 DIR*d=opendir(dir);if(!d)return 0;struct dirent*e;uint8_t*res=0;
 while(!res&&(e=readdir(d))){
  int ln=strlen(e->d_name);if(ln<4||strcasecmp(e->d_name+ln-4,".iwd"))continue;
  char path[1400];snprintf(path,sizeof path,"%s/%s",dir,e->d_name);
  FILE*f=fopen(path,"rb");if(!f)continue;
  fseek(f,0,SEEK_END);long fsz=ftell(f);long tail=fsz>65557?65557:fsz;
  uint8_t*buf=malloc(tail);fseek(f,fsz-tail,SEEK_SET);
  if(fread(buf,1,tail,f)==(size_t)tail){
   long eo=-1;for(long i=tail-22;i>=0;i--)if(rd32le(buf+i)==0x06054b50){eo=i;break;}
   if(eo>=0){uint32_t cdsz=rd32le(buf+eo+12),cdoff=rd32le(buf+eo+16);
    uint8_t*cd=malloc(cdsz);fseek(f,cdoff,SEEK_SET);
    if(fread(cd,1,cdsz,f)==cdsz){
     for(uint32_t o=0;o+46<=cdsz&&rd32le(cd+o)==0x02014b50;){
      uint32_t method=rd16le(cd+o+10),csz=rd32le(cd+o+20),usz=rd32le(cd+o+24);
      uint32_t nl=rd16le(cd+o+28),xl=rd16le(cd+o+30),cl=rd16le(cd+o+32),loff=rd32le(cd+o+42);
      char name[512];uint32_t cn=nl<511?nl:511;memcpy(name,cd+o+46,cn);name[cn]=0;
      if(!strcasecmp(name,want)){
       uint8_t lh[30];fseek(f,loff,SEEK_SET);
       if(fread(lh,1,30,f)==30){fseek(f,loff+30+rd16le(lh+26)+rd16le(lh+28),SEEK_SET);
        uint8_t*comp=malloc(csz?csz:1);
        if(fread(comp,1,csz,f)==csz){
         if(method==0){res=comp;*outlen=usz;}
         else if(method==8){res=malloc(usz?usz:1);z_stream zs={0};
          zs.next_in=comp;zs.avail_in=csz;zs.next_out=res;zs.avail_out=usz;
          if(inflateInit2(&zs,-15)!=Z_OK||inflate(&zs,Z_FINISH)!=Z_STREAM_END){free(res);res=0;}
          else *outlen=usz;inflateEnd(&zs);free(comp);}
         else free(comp);
        } else free(comp);
       }
       break;
      }
      o+=46+nl+xl+cl;
     }
    }
    free(cd);
   }
  }
  free(buf);fclose(f);
 }
 closedir(d);return res;
}
static struct{char path[256];uint32_t va,len;int ch;uint32_t rate;} g_scache[128];static int g_nscache;
static void miles_open_stream(void){
 char want[256];snprintf(want,sizeof want,"%s",(char*)G2H(ARG(1)));
 for(char*p=want;*p;p++)if(*p=='\\')*p='/';
 for(int i=0;i<g_nscache;i++)if(!strcasecmp(g_scache[i].path,want)){
  uint32_t h=tm_galloc(64);memset(G2H(h),0,64);
  if(g_nmiles<512){g_miles[g_nmiles].h=h;g_miles[g_nmiles].v=tm_miles_new();g_nmiles++;}
  tm_miles_set(miles_of(h),g_scache[i].va,g_scache[i].len,g_scache[i].ch,16,g_scache[i].rate);
  wr32(h+32,g_scache[i].rate);wr32(h+36,g_scache[i].ch);wr32(h+40,g_scache[i].len);
  tm_miles_play(miles_of(h),1,-1); RET(h,3);return;
 }
 uint32_t mlen=0;uint8_t*mp3=iwd_read(want,&mlen);
 if(!mp3){char path[1400];snprintf(path,sizeof path,"%s/%s",g_game_dir,want);
  FILE*f=fopen(path,"rb");if(f){fseek(f,0,SEEK_END);mlen=ftell(f);fseek(f,0,SEEK_SET);
   mp3=malloc(mlen?mlen:1);if(fread(mp3,1,mlen,f)!=mlen){free(mp3);mp3=0;}fclose(f);}}
 if(!mp3){TM_INFO("AIL stream not found %s",want);RET(0,3);return;}
 if(mlen>44&&!memcmp(mp3,"RIFF",4)){
  int wch=2,wbits=16;uint32_t wrate=44100;uint8_t*data=0;uint32_t dlen=0;
  for(uint32_t o=12;o+8<=mlen;){uint32_t csz=rd32le(mp3+o+4);
   if(!memcmp(mp3+o,"fmt ",4)){wch=rd16le(mp3+o+10);wrate=rd32le(mp3+o+12);wbits=rd16le(mp3+o+22);}
   if(!memcmp(mp3+o,"data",4)){data=mp3+o+8;dlen=csz;if(o+8+dlen>mlen)dlen=mlen-o-8;break;}
   o+=8+csz+(csz&1);}
  if(!data||wbits!=16){free(mp3);TM_INFO("AIL wav bad %s bits=%d",want,wbits);RET(0,3);return;}
  uint32_t va=tm_galloc(dlen);memcpy(G2H(va),data,dlen);free(mp3);
  TM_INFO("AIL stream ok %s wav pcm=%u ch=%d rate=%u",want,dlen,wch,wrate);
  if(g_nscache<128){snprintf(g_scache[g_nscache].path,256,"%s",want);
   g_scache[g_nscache].va=va;g_scache[g_nscache].len=dlen;
   g_scache[g_nscache].ch=wch;g_scache[g_nscache].rate=wrate;g_nscache++;}
  uint32_t h=tm_galloc(64);memset(G2H(h),0,64);
  if(g_nmiles<512){g_miles[g_nmiles].h=h;g_miles[g_nmiles].v=tm_miles_new();g_nmiles++;}
  tm_miles_set(miles_of(h),va,dlen,wch,16,wrate);
  wr32(h+32,wrate);wr32(h+36,wch);wr32(h+40,dlen);
  tm_miles_play(miles_of(h),1,-1); RET(h,3);return;
 }
 mp3dec_t dec;mp3dec_init(&dec);
 uint32_t cap=1<<20,used=0;int16_t*pcm=malloc(cap*2);int ch=2;uint32_t rate=44100;
 uint32_t off=0;static int16_t frame[MINIMP3_MAX_SAMPLES_PER_FRAME];
 while(off<mlen){mp3dec_frame_info_t info;
  int samples=mp3dec_decode_frame(&dec,mp3+off,mlen-off,frame,&info);
  if(info.frame_bytes<=0)break;off+=info.frame_bytes;
  if(samples>0){ch=info.channels;rate=info.hz;
   if(used+samples*ch>cap){cap=(used+samples*ch)*2;pcm=realloc(pcm,cap*2);}
   memcpy(pcm+used,frame,samples*ch*2);used+=samples*ch;}
 }
 free(mp3);
 if(!used){free(pcm);TM_INFO("AIL stream decode empty %s",want);RET(0,3);return;}
 uint32_t va=tm_galloc(used*2);memcpy(G2H(va),pcm,used*2);free(pcm);
 TM_INFO("AIL stream ok %s pcm=%u ch=%d rate=%u",want,used*2,ch,rate);
 if(g_nscache<128){snprintf(g_scache[g_nscache].path,256,"%s",want);
  g_scache[g_nscache].va=va;g_scache[g_nscache].len=used*2;
  g_scache[g_nscache].ch=ch;g_scache[g_nscache].rate=rate;g_nscache++;}
 uint32_t h=tm_galloc(64);memset(G2H(h),0,64);
 if(g_nmiles<512){g_miles[g_nmiles].h=h;g_miles[g_nmiles].v=tm_miles_new();g_nmiles++;}
 tm_miles_set(miles_of(h),va,used*2,ch,16,rate);
 wr32(h+32,rate);wr32(h+36,ch);wr32(h+40,used*2);
 tm_miles_play(miles_of(h),1,-1); RET(h,3);
}
static void miles_pause_stream(void){TM_INFO("AIL pause_stream %X %u",ARG(0),ARG(1));tm_miles_play(miles_of(ARG(0)),!ARG(1),-1);RET(0,2);}
static void miles_stream_handle(void){RET(ARG(0),1);}

static void miles_stream_info(void){
 uint32_t h=ARG(0);uint32_t rate=h?rd32(h+32):44100;uint32_t ch=h?rd32(h+36):2;uint32_t len=h?rd32(h+40):0;
 if(!rate)rate=44100;if(!ch)ch=2;
 if(ARG(1))wr32(ARG(1),rate*ch*2);
 if(ARG(2))wr32(ARG(2),ch==2?3:1);
 if(ARG(3))wr32(ARG(3),ch);
 if(ARG(4))wr32(ARG(4),len/(ch*2));
 TM_INFO("AIL stream_info %X rate=%u ch=%u len=%u",h,rate,ch,len);
 RET(0,5);
}
