#include <stdio.h>
#include "piano_data.h"
int main(int c,char**v){FILE*f=fopen(v[1],"wb");unsigned h[4]={PK_NZONE,sizeof PK_MODE/sizeof PK_MODE[0],sizeof PK_ATK,0};
fwrite(h,4,4,f);fwrite(PK_ZONE,sizeof PK_ZONE,1,f);fwrite(PK_MODE,sizeof PK_MODE,1,f);fwrite(PK_ATK,sizeof PK_ATK,1,f);
printf("%u zonas %u modos %u ataque, zona %u modo %u\n",h[0],h[1],h[2],(unsigned)sizeof(pk_zone),(unsigned)sizeof(pk_mode));return 0;}
