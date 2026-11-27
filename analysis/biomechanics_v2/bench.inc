// Included in the standalone arena to exercise its actual transfer and shape routines.
namespace {
constexpr int bench_side=16, bench_n=500;
double wrap(double v) { return v-bench_side*std::floor(v/bench_side); }
double shortest(double v) { return v-bench_side*std::nearbyint(v/bench_side); }
struct Digest {
    uint64_t h=1469598103934665603ULL;
    void addi(uint64_t x) { h=(h^x)*1099511628211ULL; }
    void add(double d) { addi(std::bit_cast<uint64_t>(d)); }
};

void benchmark(int workers,int steps) {
    omp_set_dynamic(0);
    World w(942,"baseline",bench_n);
    Random r{987654}; std::vector<Motion> pose(bench_n);
    std::vector<Count> heat(bench_n);
    std::vector<double> pending(bench_n);
    std::vector<int> contact(bench_n,-1),next(bench_n);
    std::array<int,cells> heads;
    for(int i=0;i<bench_n;++i) {
        pose[i]={bench_side*r.u(),bench_side*r.u(),0,0,6.28318530718*r.u(),0};
    }
    for(int p=0;p<cells;++p) {
        w.dead.push_back({p,p,900,900*tissue_energy,0,-1,80.});
    }
    auto [m0,e0]=w.stocks();
    Count hits=0,handled=0,worst=0;
    auto start=std::chrono::steady_clock::now();
    for(int tick=0;tick<steps;++tick) {
        // Fixed-size identity chunks, independent updates. Contact impulses and claims use stable order.
        #pragma omp parallel for schedule(static,32) num_threads(workers) if(workers>1)
        for(int i=0;i<bench_n;++i) {
            auto& a=w.animals[i]; auto& m=pose[i];
            auto basal=std::min(a.b.charge_uJ,uj(a.s.basal*dt));
            a.b.charge_uJ-=basal;
            double phase=tick*.019+i*1.7;
            LocomotionWrenchV2 req{a.s.force*(.7+.3*std::cos(phase)),a.s.force*.40*std::sin(phase),
                                   a.s.force*a.s.arm*.47*std::sin(.7*phase)};
            auto work=step(a.s,m,req,a.b.charge_uJ);
            a.b.charge_uJ-=work.debit; heat[i]=basal+work.heat;
            m.x=wrap(m.x); m.y=wrap(m.y);
        }
        heads.fill(-1);
        for(int i=bench_n-1;i>=0;--i) {
            int p=int(pose[i].y)*bench_side+int(pose[i].x);
            next[i]=heads[p]; heads[p]=i;
            if(heat[i]<0) throw std::runtime_error("negative motor dissipation");
            w.heat+=heat[i];
        }
        for(int i=0;i<bench_n;++i) {
            auto& a=w.animals[i]; auto& m=pose[i];
            const int cx=int(m.x),cy=int(m.y);
            for(int y=-1;y<=1;++y) for(int x=-1;x<=1;++x) {
                int p=((cy+y+bench_side)%bench_side)*bench_side+(cx+x+bench_side)%bench_side;
                for(int j=heads[p];j>=0;j=next[j]) {
                    if(j<=i) continue;
                    auto& b=w.animals[j]; auto& n=pose[j];
                    double dx=shortest(n.x-m.x), dy=shortest(n.y-m.y);
                    double rr=.5*(a.s.width+b.s.width), d2=dx*dx+dy*dy;
                    if(d2>=rr*rr || d2<1.e-18) continue;
                    double d=std::sqrt(d2); dx/=d; dy/=d;
                    double approach=(n.vx-m.vx)*dx+(n.vy-m.vy)*dy;
                    if(approach>=0) continue;
                    double impulse=-1.25*approach/(1/a.s.kg+1/b.s.kg);
                    Count before=kinetic(a.s,m)+kinetic(b.s,n);
                    Motion ma=m, mb=n;
                    ma.vx-=impulse*dx/a.s.kg; ma.vy-=impulse*dy/a.s.kg;
                    mb.vx+=impulse*dx/b.s.kg; mb.vy+=impulse*dy/b.s.kg;
                    Count loss=before-kinetic(a.s,ma)-kinetic(b.s,mb);
                    if(loss<0) continue; // sub-quantum impulse
                    m=ma; n=mb; w.heat+=loss; ++hits;
                }
            }
        }
        for(int i=0;i<bench_n;++i) {
            auto& a=w.animals[i]; auto& m=pose[i];
            int p=int(m.y)*bench_side+int(m.x); a.patch=p;
            // Each cell has one stationary object. Displacement can break mouth contact.
            if(std::hypot(m.x-int(m.x)-.5,m.y-int(m.y)-.5)>.38 || !w.dead[p].grams) {
                a.locked=-1; contact[i]=-1; pending[i]=0; continue;
            }
            if(contact[i]!=p) { contact[i]=p; pending[i]=0; }
            a.locked=p;
            pending[i]+=dt*oral_rate(a.s,a.b.allocation,w.dead[p].surface_N_m,false);
            if(pending[i]<1) continue;
            int g=int(pending[i]); pending[i]-=g;
            double kg=a.s.kg,inertia=a.s.inertia;
            Count before=kinetic(a.s,m);
            w.eat_dead(a,w.dead[p],g); ++handled;
            m.vx*=kg/a.s.kg; m.vy*=kg/a.s.kg; m.omega*=inertia/a.s.inertia;
            w.heat+=before-kinetic(a.s,m);
        }
        auto [mass,energy]=w.stocks();
        Count kin=0;
        for(int i=0;i<bench_n;++i) kin+=kinetic(w.animals[i].s,pose[i]);
        if(mass!=m0) throw std::runtime_error("benchmark matter");
        worst=std::max(worst,Count(std::abs(energy+w.heat+kin-e0)));
        if(worst) throw std::runtime_error("benchmark energy");
    }
    auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    Digest d; d.addi(w.heat); d.addi(hits); d.addi(handled); d.addi(steps);
    for(int i=0;i<bench_n;++i) {
        const auto& a=w.animals[i]; const auto& m=pose[i];
        for(double f:a.b.allocation.f) d.add(f);
        for(double v:{a.b.allocation.adult_kg,a.b.allocation.fibre,a.wound,a.plant_trace,a.meat_trace,
                      m.x,m.y,m.vx,m.vy,m.heading,m.omega,pending[i]}) d.add(v);
        for(auto v:{a.id,a.age,a.lifespan,a.patch,a.b.grams,a.b.brood_g,a.locked,contact[i]}) d.addi(v);
        d.addi(a.b.charge_uJ);
    }
    for(const auto& c:w.dead) { d.addi(c.id); d.addi(c.grams); d.addi(c.energy_uJ); }
    for(const auto& p:w.env) { d.addi(p.flux.plant_g); d.addi(p.flux.mineral_g); }
    std::cout<<"{\"workers\":"<<workers<<",\"ticks\":"<<steps<<",\"ms_per_tick\":"<<elapsed/steps
             <<",\"digest\":\""<<d.h<<"\",\"collision_impulses\":"<<hits
             <<",\"bite_transfers\":"<<handled<<",\"eaten_g\":"<<w.eaten_meat
             <<",\"energy_error_uJ\":"<<worst<<"}\n";
}
}

namespace {
void fixtures() {
    World w(8001,"baseline",1);
    auto& a=w.animals.front();
    auto g=a.b.allocation;
    g.f={.38,.06,.16,.08,.17,.15};
    BodyBudgetV2 runner_body{1000,capacity(1000,g),0,g};
    auto runner=express(runner_body);
    auto visible=visual(runner_body,runner);
    auto admitted=sensory_grant(runner_body,runner,64,10000,dt);
    runner_body.charge_uJ=0;
    auto blank=sensory_grant(runner_body,runner,64,10000,dt);
    if(admitted.rays<=0 || admitted.debit_uJ<=0 || blank.rays || blank.network_ops ||
       visible.width_m!=runner.width) throw std::runtime_error("sensor or visual contract");
    g.f={.09,.57,.09,.045,.12,.085};
    auto tank=express({64000,capacity(64000,g),0,g});
    Genome biting{64.,{.15,.10,.10,.08,.42,.15},.25};
    auto skull=express({64000,0,0,biting});
    auto soft_rate=oral_rate(skull,biting,65+50000*runner.shell_m,false);
    auto plated_rate=oral_rate(skull,biting,65+50000*tank.shell_m,false);
    if(!(plated_rate>0 && plated_rate<soft_rate)) throw std::runtime_error("shell processing");
    Motion rest{}, full{}, combined{}, empty{};
    auto f=runner.force;
    step(runner,full,{f,0,0},uj(100));
    step(runner,combined,{f,0,f*runner.arm},uj(100));
    auto dry=step(runner,empty,{f,f,f*runner.arm},0);
    if(dry.debit || kinetic(runner,empty) || !(combined.vx<full.vx && combined.omega>0))
        throw std::runtime_error("wrench budget");
    // Track the long straight trajectory separately from the continuous terminal prediction.
    Count charge=uj(1e6);
    for(int t=0;t<10800;++t) { auto work=step(runner,rest,{f,0,0},charge); charge-=work.debit; }
    if(std::abs(rest.vx-runner.terminal)>.015*runner.terminal) throw std::runtime_error("straight equilibrium");
    int grams=a.b.grams;
    w.die(a,-1); w.animals.clear();
    int complete=0;
    for(int k=1;k<=160;++k) {
        w.advance();
        if(w.dead.empty() && !complete) complete=k;
    }
    if(!complete || w.grown==0 || w.matter_residual || w.energy_residual)
        throw std::runtime_error("carcass remineralization");
    std::cout<<"{\"runner_m_s\":"<<runner.terminal<<",\"runner_60hz_m_s\":"<<rest.vx
             <<",\"tank_m_s\":"<<tank.terminal<<",\"runner_a\":"<<runner.force/runner.kg
             <<",\"tank_a\":"<<tank.force/tank.kg<<",\"mixed_forward_ratio\":"<<combined.vx/full.vx
             <<",\"soft_carcass_g_s\":"<<soft_rate<<",\"tank_carcass_g_s\":"<<plated_rate
             <<",\"sensor_rays\":"<<admitted.rays<<",\"sensor_ops\":"<<admitted.network_ops
             <<",\"sensor_debit_uJ\":"<<admitted.debit_uJ<<",\"unfunded_rays\":"<<blank.rays
             <<",\"unfunded_kinetic_uJ\":"<<kinetic(runner,empty)<<",\"carcass_g\":"<<grams
             <<",\"rounds_to_mineralize\":"<<complete<<",\"new_plant_g\":"<<w.grown<<"}\n";
}
}
