#include "remote.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    lm_remote r={0};
    lm_receive(&r,false,2,true,true);
    assert(!lm_take(&r,false));
    lm_receive(&r,true,2,true,false);
    assert(lm_take(&r,false));
    lm_receive(&r,true,2,true,false);
    lm_remote_tick(&r,2);
    assert(!lm_take(&r,false));
    lm_receive(&r,true,2,true,false);
    lm_receive(&r,true,2,false,true);
    assert(r.chat_ttl==0 && r.count==1 && !lm_take(&r,true));
    for(int i=0;i<30;i++) lm_receive(&r,true,2,false,true);
    assert(r.count==5);
    for(int i=0;i<5;i++){
        assert(lm_take(&r,false));
        assert(!lm_take(&r,false));
        lm_remote_tick(&r,2);
    }
    assert(!lm_take(&r,false));
    lm_receive(&r,true,2,false,true);
    lm_remote_tick(&r,14);
    lm_receive(&r,true,2,false,true);
    lm_remote_tick(&r,2);
    assert(r.count==1 && r.rewards[0]==13);
    lm_receive(&r,false,2,false,false);
    assert(!lm_take(&r,false) && r.count==0);
    lm_receive(&r,true,2,true,false);
    lm_remote_tick(&r,1.1f);
    assert(!lm_take(&r,false));
    puts("PASS remote: opt-in, cooldown, priority, queue, expiry, reset");
}
