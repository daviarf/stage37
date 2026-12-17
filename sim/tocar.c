#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "palco.h"
/* tocar.exe banco.plb eventos.txt saida.f32 : cada linha "ms cmd a b" */
static unsigned char bk[4<<20];
int main(int c,char**v){float l[32],r[32],a,b,ms;char cmd[16];int k,mx=0;double t=0;FILE*f=fopen(v[1],"rb"),*o;
static const float FX[8]={.5f,.45f,.35f,.40f,.0f,.4f,.45f,.45f};
if(!f)return 2;fread(bk,1,sizeof bk,f);fclose(f);f=fopen(v[2],"r");o=fopen(v[3],"wb");
pk_init();if(pk_bank(bk)){puts("banco recusado");return 3;}
for(k=0;k<8;k++)if(pk_slot(k))pk_fx(k,FX[pk_slot(k)->type]);pk_reverb(.30f);pk_level(0,.7225f);pk_level(1,.36f);
while(fscanf(f,"%f %15s %f %f",&ms,cmd,&a,&b)==4){
 while(t<ms){pk_render(l,r);t+=32000.0/44100;if(pk_voices()>mx)mx=pk_voices();for(k=0;k<32;k++){fwrite(l+k,4,1,o);fwrite(r+k,4,1,o);}}
 if(!strcmp(cmd,"on"))pk_note_on(a,b);else if(!strcmp(cmd,"off"))pk_note_off(a);else if(!strcmp(cmd,"sus"))pk_sustain(a);
 else if(!strcmp(cmd,"part"))pk_part(a,b);else if(!strcmp(cmd,"les"))pk_leslie(a);
 else if(!strcmp(cmd,"lev"))pk_level(a,b);else if(!strcmp(cmd,"rev"))pk_reverb(a);else if(!strcmp(cmd,"prel"))pk_release(a);else if(!strcmp(cmd,"tone"))pk_tone(a,b);else if(!strcmp(cmd,"fx"))pk_fx(a,b);}
printf("vozes max %d\n",mx);fclose(o);return 0;}
