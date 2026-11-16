/* Diagnostic uses the same upstream DDX as the desktop. */
#include "savage_fullscreen_fixture.inc"
static unsigned checkpoints,lines,refuse;
static int diagnostic_evidence(void *arg){(void)arg;return ++checkpoints==refuse?-EIO:0;}
static void diagnostic_record(void *arg,const char *line){(void)arg;CHECK(strstr(line,"Savage DDX diagnostic"));lines++;}
int main(void)
{
    static struct savage2d probe;
    for(unsigned bpp=16;bpp<=32;bpp+=16)for(unsigned scenario=0;scenario<3;scenario++){
        service_prepare(bpp,100,64);CHECK(!test_engine.ops.stop(&test_engine));
        struct savage_io io=model_io();struct savage_sweep_result result;
        uint32_t offset=64*device.pitch;uint8_t *scratch=device.mapped+offset;
        uint8_t saved[32];memcpy(saved,scratch,sizeof(saved));
        checkpoints=lines=0;refuse=scenario==2?2:0;
        int e=savage2d_sweep_model(&probe,&io,&device,true,scratch,offset,
            scenario==1?0:m.us+500000,diagnostic_record,diagnostic_evidence,NULL,&result);
        CHECK(result.restored && !memcmp(saved,scratch,sizeof(saved)));
        if(!scenario)CHECK(!e && result.tried==1 && result.passed==1 && result.completed==1 && result.first==0 && checkpoints==2 && lines==1);
        else CHECK(e==-ETIMEDOUT && !result.tried && !result.passed);
        service_finish(100);
    }
    puts("Savage upstream diagnostic: 16/32-bpp pixels, durable admission, deadline and scratch restoration PASS");return failures?1:0;
}
