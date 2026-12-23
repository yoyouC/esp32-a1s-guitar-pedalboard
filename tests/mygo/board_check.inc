// Opt-in, muted hardware check. Use a separate, disposable NVS namespace.
// First boot writes one record, second boot verifies and removes that key.
#include "nvs.h"
static int self_check(ui_t *s){
    if(!s->global[3])return -1;
    if(s->total==11){
        if(strcmp(s->bank[10].name,factory[1].name))return -2;
        s->cur=10;s->live=factory[1];
        if(dirty(s))return -3;
        nvs_handle_t h;
        if(nvs_open(MYGO_BANK,NVS_READWRITE,&h)!=ESP_OK)return -4;
        bool ok=nvs_erase_key(h,"p10")==ESP_OK&&nvs_commit(h)==ESP_OK;
        nvs_close(h);
        return ok?2:-5;
    }
    if(s->total!=10)return -6;
    for(int i=1;i<=10;i++){
        ui_event(s,(event_t){B,0});sync_panel(s);
        if(s->cur!=i%10||dirty(s)||!s->global[3])return -10-i;
    }
    for(int i=0;i<SLOTS;i++){
        for(int j=0;j<slots[i].count;j++){
            voice_t v={.model=j};
            const model_t *m=model(i,&v);
            for(int n=0;n<m->count;n++)v.values[n]=m->p[n].def;
            if(!apply_voice(i,&v))return -100-m->art;
            sync_panel(s);
            const voice_t *actual=s->live.slot+i;
            if(actual->model!=j||memcmp(actual->values,v.values,sizeof v.values))return -200-m->art;
        }
    }
    if(!recall(factory,&s->live))return -7;
    sync_panel(s);
    if(dirty(s)||!s->global[3])return -8;
    if(!set_global(4,1)||!tuner_mute(true)||!tuner_mute(false)||!set_global(4,0))return -9;
    return persist(10,factory+1)?1:-99;
}
