/* The audible GM map must not collapse back to sixteen family timbres. */
#include <ciuki/midi_fm.h>
#include <stdio.h>
#include <string.h>
static uint8_t registers[MIDI_FM_REGISTERS];
static void output(void *ctx,unsigned reg,uint8_t value)
{ (void)ctx;registers[reg]=value; }
int main(void)
{
    uint32_t hashes[128];unsigned unique=0;
    for(unsigned program=0;program<128;program++) {
        struct midi_fm m;memset(registers,0,sizeof(registers));midi_fm_reset(&m,output,0);
        uint8_t bytes[]={0xc0,(uint8_t)program,0x90,60,127};
        for(unsigned i=0;i<sizeof(bytes);i++)midi_fm_byte(&m,bytes[i],output,0);
        uint32_t hash=2166136261u;
        for(unsigned i=0;i<sizeof(registers);i++)hash=(hash^registers[i])*16777619u;
        unsigned i=0;for(;i<unique && hashes[i]!=hash;i++);
        if(i==unique)hashes[unique++]=hash;
    }
    printf("MIDI GM bank: %u distinct rendered program register images\n",unique);
    if(unique!=128)return 1;
    puts("PASS full program-bank mapping (old sixteen-family mapper rejected)");return 0;
}
