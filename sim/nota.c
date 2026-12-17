#include <stdio.h>
#include <stdlib.h>
#include "palco.h"
/* nota.exe saida.f32 snd nota vel segundos_tecla segundos_total */
int main(int c,char**v){float l[32],r[32];int i,k;FILE*f=fopen(v[1],"wb");int on=atof(v[5])*44100/32,n=atof(v[6])*44100/32;
pk_init();pk_part(0,atoi(v[2]));pk_level(0,1);pk_reverb(0);for(i=0;i<200;i++)pk_render(l,r);
pk_note_on(atoi(v[3]),atoi(v[4]));for(i=0;i<n;i++){if(i==on)pk_note_off(atoi(v[3]));pk_render(l,r);for(k=0;k<32;k++){fwrite(l+k,4,1,f);fwrite(r+k,4,1,f);}}fclose(f);return 0;}
