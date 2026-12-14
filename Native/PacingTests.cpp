#include "GpuPacing.h"
#include <cstdio>
#include <limits>
#include <thread>

#define REQUIRE(x) do { if (!(x)) { std::printf("Failed at line %d: %s\n",__LINE__,#x); return 1; } } while(0)

int main()
{
    GpuPacing p,other;
    REQUIRE(p.request(1000)==1000);
    REQUIRE(p.publish(3,1001)==1000);
    REQUIRE(p.publish(3,1008)==0);
    REQUIRE(p.request(1009)==0);
    REQUIRE(other.request(1009)==1000);
    REQUIRE(p.publish(6.25f,1014)==500);
    REQUIRE(p.publish(9,1020)==1000);
    REQUIRE(p.publish(3,1026)==1000);
    REQUIRE(p.publish(3,1032)==0);
    REQUIRE(p.request(1133)==1000);
    REQUIRE(p.publish(3,1134)==1000);
    REQUIRE(p.publish(3,1140)==0);
    REQUIRE(p.publish(0,1145)==1000);
    REQUIRE(p.publish(3,1150)==1000);
    REQUIRE(p.publish(std::numeric_limits<float>::quiet_NaN(),1155)==1000);
    REQUIRE(p.publish(3,1160)==1000);
    REQUIRE(p.publish(6.25f,1165)==500);

    uint32_t count,us;
    p.collect(count,us);
    REQUIRE(count==3 && us==2000);
    auto worker=[&] { for(int i=0;i<10000;++i) p.request(1170); };
    std::thread a(worker),b(worker);
    a.join();
    b.join();
    p.collect(count,us);
    REQUIRE(count==20000 && us==10000000);
    p.collect(count,us);
    REQUIRE(!count && !us);
    REQUIRE(p.publish(7.f,1172)==1000);
    REQUIRE(p.publish(5.5f,1174)==1000);
    REQUIRE(p.publish(5.5f,1176)==0);
    GpuPacing fixed(false);
    REQUIRE(fixed.publish(3,1175)==1000 && fixed.publish(3,1180)==1000);
    REQUIRE(fixed.request(1181)==1000);
    GpuPacing scheduler;
    REQUIRE(!scheduler.tryLimitFrame());
    {
        GpuPacing::AdaptiveBatch job(scheduler);
        REQUIRE(scheduler.tryLimitFrame() && scheduler.tryLimitFrame());
        REQUIRE(!scheduler.framePaced(5000));
        scheduler.publish(6,5001);
        REQUIRE(!scheduler.framePaced(5001));
        scheduler.publish(7,5008);
        REQUIRE(scheduler.framePaced(5009));
        REQUIRE(!scheduler.framePaced(5109));
        scheduler.publish(9,5016);
        REQUIRE(!scheduler.framePaced(5016));
        scheduler.publish(5,5023);
        REQUIRE(!scheduler.framePaced(5024));
        scheduler.publish(5,5030);
        REQUIRE(scheduler.framePaced(5031));
    }
    REQUIRE(!scheduler.tryLimitFrame() && !scheduler.framePaced(5031));
    {
        GpuPacing::AdaptiveBatch next(scheduler);
        REQUIRE(!scheduler.framePaced(5032));
        REQUIRE(scheduler.tryLimitFrame() && scheduler.framePaced(5032));
        scheduler.publish(0,5033);
        REQUIRE(!scheduler.framePaced(5033));
    }
    GpuPacing::AdaptiveBatch manual(fixed);
    REQUIRE(fixed.tryLimitFrame() && !fixed.framePaced(1181));
    std::puts("Frame budgets, stale data, isolation and two-worker accounting passed");
}
