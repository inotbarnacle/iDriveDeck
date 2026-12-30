#include "warm_progress.h"
#include <assert.h>

int main() {
    WarmProgress progress;
    warm_frame data={{1000,1000,1000},{40,47,15}};
    assert(progress.update(data,7)<0);
    data.sample[0]=data.sample[1]=data.sample[2]=16000;
    data.celsius[0]=50;
    data.celsius[1]=52;
    data.celsius[2]=20;
    assert(progress.update(data,7)==69);
    assert(progress.update(data,3)<0);
    data.celsius[0]=85;
    data.celsius[1]=75;
    data.celsius[2]=40;
    assert(progress.update(data,7)==0);
    data.celsius[0]=82;
    assert(progress.update(data,7)==0);
    data.celsius[0]=80;
    assert(progress.update(data,7)<0);
    assert(progress.update(data,3)<0);

    // A manual gearbox: oil and coolant alone give the estimate, the target and its hysteresis.
    WarmProgress manual;
    warm_frame two={{1000,1000,WARM_NOT_FITTED},{40,47,0}};
    assert(manual.update(two,3,3)<0);
    two.sample[0]=two.sample[1]=16000;
    two.celsius[0]=50;
    two.celsius[1]=52;
    assert(manual.update(two,3,3)==69);
    assert(manual.update(two,1,3)<0);
    two.celsius[0]=85;
    two.celsius[1]=75;
    assert(manual.update(two,3,3)==0);
    two.celsius[0]=82;
    assert(manual.update(two,3,3)==0);
    two.celsius[0]=80;
    assert(manual.update(two,3,3)<0);
}
