#include "biomechanics_v2.h"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>
#include <omp.h>

using namespace bio;
using std::uint64_t;
namespace {
constexpr int side=16, cells=side*side;
constexpr double round_s=30.;
constexpr int basal_mat_g=220; // attached phototrophic mat, 2.2 g per square metre
uint64_t mix(uint64_t a) {
    a = (a ^ (a >> 30)) * 0xbf58476d1ce4e5b9ULL;
    a = (a ^ (a >> 27)) * 0x94d049bb133111ebULL;
    return a ^ (a >> 31);
}
struct Random {
    uint64_t state;
    double u() { state+=0x9e3779b97f4a7c15ULL; return (mix(state)>>11)*0x1.p-53; }
    int index(int n) { return int(u()*n); }
    double symmetric() { return u()+u()+u()-1.5; }
};
int neighbour(int p,int d) {
    const int x=p%side, y=p/side;
    static constexpr int dx[]={1,0,-1,0}, dy[]={0,1,0,-1};
    return ((y+dy[d]+side)%side)*side+(x+dx[d]+side)%side;
}
struct Patch {
    SolarPatchFluxV2 flux{};
    double light, clearance, resistance, cover;
    int kind;
    std::vector<int> animals, carrion;
};
struct Animal {
    BodyBudgetV2 b;
    Shape s;
    int id, patch, age, lifespan, generation, locked=-1, kills=0;
    double wound=0, plant_trace=0, meat_trace=0;
    std::array<double,3> forage{};
    int bearing=0;
    double free_s=round_s;
};
struct Stats {
    int n, plant=0, mixed=0, animal=0, unfed=0, killers=0, founders=0, max_gen=0;
    Count plant_g=0, carrion_g=0;
};
struct World {
    int seed, tick=0, next_id=0, next_carcass=0;
    std::string arm;
    bool common_motor, instant, unlimited, abrasive, plants_only;
    Random founding;
    std::array<Patch,cells> env;
    std::vector<Animal> animals;
    std::vector<CarcassPoolV2> dead;
    std::vector<int> roster;
    Count heat=0, reflected=0, sunlight=0, imported_g=0, imported_e=0, initial_e=0, initial_m=0;
    Count material_deaths=0, kills=0, bites=0, scavenged=0, own_kill=0, births=0, natural=0, starved=0;
    struct Renewal {
        Count primary=0, plant_in=0, meat_in=0, plant_bound=0, meat_bound=0;
        Count dead_g=0, deaths=0, age=0;
    } renewal;
    Count mouth_rounds=0, late_mouth=0, late_wear=0, late_starved=0;
    double animal_death_equiv=0, old_death_equiv=0;
    Count grown=0, eaten_plant=0, eaten_meat=0, litter=0, matter_residual=0, energy_residual=0;
    Count second_meals=0, second_kills=0, second_births=0, predator_births=0;
    std::vector<Stats> trace;
    std::vector<Animal> founder_sample;
    World(int seed_,std::string arm_,int initial,double irradiance=2.9): seed(seed_),arm(arm_),
        common_motor(arm=="common_motor" || arm=="clone_motor" || arm=="abrasive_motor"),instant(arm=="instant"),unlimited(arm=="demand_fed"),
        abrasive(arm=="abrasive" || arm=="abrasive_motor" || arm=="abrasive_plant_only"),
        plants_only(arm=="plant_only" || arm=="abrasive_plant_only"),
        founding{uint64_t(seed_)} {
        for (int i=0;i<cells;++i) {
            auto& p=env[i];
            // Coordinates set the same habitat, local light and fissure geometry for all arms.
            double u=(mix(i+937)>>11)*0x1.p-53;
            p.kind=u<.255?2:(u<.52?1:0);
            p.cover=p.kind==2?.74:(p.kind==1?.55:.09);
            p.clearance=p.kind==2?.145:2.;
            p.resistance=p.kind==1?230.:(p.kind==2?38.:52.);
            p.light=irradiance*(1-.32*p.cover); // effective photosynthetically usable W/m^2
            p.flux={1050,8650,0,0};
        }
        for (int i=0;i<initial;++i) {
            Genome g;
            g.adult_kg=std::exp(std::log(1.85)+1.02*founding.symmetric());
            g.adult_kg=std::clamp(g.adult_kg,.5,85.);
            constexpr std::array<double,tissues> centre{.22,.14,.20,.065,.20,.175};
            for(int k=0;k<tissues;++k) g.f[k]=centre[k]*std::exp(1.1*founding.symmetric());
            allocate(g.f);
            g.fibre=.02+.96*founding.u();
            if(arm=="clone" || arm=="clone_motor") {
                g={1.85,centre,.5}; allocate(g.f);
            }
            const int grams=std::lround(1000*g.adult_kg);
            BodyBudgetV2 b{grams,capacity(grams,g)/2,0,g};
            const auto s=express(b,common_motor);
            int p=founding.index(cells);
            while(s.width>env[p].clearance) p=neighbour(p,founding.index(4));
            // Place founders by drawing their matter from the whole closed initial stock.
            int needed=grams;
            for(int k=0;needed && k<cells;++k) {
                auto& soil=env[(p+k)%cells].flux.mineral_g;
                int take=std::min(needed,soil); needed-=take; soil-=take;
            }
            if(needed) throw std::runtime_error("initial founder matter unavailable");
            int life=life_rounds(founding);
            animals.push_back({b,s,next_id++,p,founding.index(life),life,0});
        }
        std::tie(initial_m,initial_e)=stocks();
        trace.push_back(census());
    }
    static int life_rounds(Random& r) {
        // Weibull distributed accumulated tissue wear. Individuals overlap generations.
        return 1+int(116*std::cbrt(-std::log(std::max(1.e-15,1-r.u()))));
    }
    std::pair<Count,Count> stocks() const {
        Count m=0,e=0;
        for(const auto& p:env) { m+=p.flux.plant_g+p.flux.mineral_g; e+=p.flux.plant_g*plant_energy+p.flux.excitation_uJ; }
        for(const auto& a:animals) {
            m+=a.b.grams+a.b.brood_g;
            e+=(a.b.grams+a.b.brood_g)*tissue_energy+a.b.charge_uJ;
        }
        for(const auto& c:dead) { m+=c.grams; e+=c.energy_uJ; }
        return {m,e};
    }
    void audit() {
        auto [m,e]=stocks();
        matter_residual=std::max(matter_residual,Count(std::abs(m-initial_m-imported_g)));
        energy_residual=std::max(energy_residual,Count(std::abs(e+heat+reflected-initial_e-sunlight-imported_e)));
        if(matter_residual || energy_residual) throw std::runtime_error("resource conservation failed");
    }
    bool renewal_window() const { return tick>360 && tick<=720; }
    void resources() {
        for(int i=0;i<cells;++i) {
            auto& p=env[i]; auto& f=p.flux;
            const Count incident=uj(100*round_s*p.light);
            // A low photosynthetic mat intercepts light beneath the reachable leaves.
            const double intercepted=-std::expm1(-.00125*f.plant_g);
            const Count absorbed=static_cast<Count>(incident*intercepted);
            const Count photo=static_cast<Count>(absorbed*(f.mineral_g/(f.mineral_g+900.)));
            f.excitation_uJ+=photo;
            int fix=std::min<Count>(f.mineral_g,f.excitation_uJ/plant_energy);
            f.excitation_uJ-=fix*plant_energy;
            f.plant_g+=fix; f.mineral_g-=fix;
            grown+=fix; f.incident_uJ+=incident; sunlight+=incident;
            reflected+=incident-absorbed; heat+=absorbed-photo;
            const double loss=.017*f.plant_g;
            int floor_loss=int(loss);
            double ticket=(mix(uint64_t(tick)*cells+i+0xad74)>>11)*0x1.p-53;
            int drop=floor_loss+(ticket<loss-floor_loss);
            // Replace senescent attached tissue first. A gram of living mat can turn
            // over whenever a gram is fixed, even with zero leaves above the bite plane.
            drop=std::min(drop,std::max(0,f.plant_g-basal_mat_g));
            f.plant_g-=drop; f.mineral_g+=drop; heat+=drop*plant_energy; litter+=drop;
            if(renewal_window()) renewal.primary+=fix-drop;
            p.animals.clear(); p.carrion.clear();
        }
        // Soil diffusion, one conservative pair flux per edge. Rotate matching and orientation.
        int offset=(tick/2)%2;
        for(int y=0;y<side;++y) for(int x=0;x<side;++x) {
            if(((tick%2?y:x)&1)!=offset) continue;
            int i=y*side+x, j=neighbour(i,tick%2);
            auto& a=env[i].flux.mineral_g; auto& b=env[j].flux.mineral_g;
            int gap=std::abs(a-b);
            int phase=(tick/4+7*i)%12;
            int delta=(gap/12+(phase<gap%12))*(a>b?1:-1);
            a-=delta; b+=delta;
        }
        for(size_t i=0;i<dead.size();++i) {
            auto& c=dead[i];
            int dec=std::min(c.grams,(c.grams+12)/13);
            Count e=dec==c.grams?c.energy_uJ:portion(c.energy_uJ,c.grams,dec);
            c.grams-=dec; c.energy_uJ-=e;
            env[c.patch].flux.mineral_g+=dec; heat+=e;
            if(c.grams) env[c.patch].carrion.push_back(int(i));
        }
    }
    void die(Animal& a,int killer) {
        if(a.meat_trace>2*a.plant_trace) animal_death_equiv+=1.;
        else if(!(a.plant_trace>2*a.meat_trace)) animal_death_equiv+=.5;
        int g=a.b.grams+a.b.brood_g;
        if(renewal_window()) {
            renewal.dead_g+=g; ++renewal.deaths; renewal.age+=a.age;
        }
        dead.push_back({next_carcass++,a.patch,g,g*tissue_energy+a.b.charge_uJ,tick,killer,65+50000*a.s.shell_m});
        env[a.patch].carrion.push_back(int(dead.size())-1);
        a.b.grams=0; a.b.brood_g=0; a.b.charge_uJ=0;
    }
    bool spend(Animal& a,Count e) {
        Count paid=std::min(e,a.b.charge_uJ);
        a.b.charge_uJ-=paid; heat+=paid;
        return paid==e;
    }
    void walk(Animal& a,Random& r) {
        const double cruise=.30*a.s.terminal;
        int d=r.index(4), p=neighbour(a.patch,d);
        if(a.locked>=0 || r.u()>.43 || a.s.width>env[p].clearance || cruise<=0) return;
        double angle=1.5707963267948966*std::min(std::abs(d-a.bearing),4-std::abs(d-a.bearing));
        // A straight bout and a rest-to-rest pivot use separate portions of the same envelope.
        // A 50% allocation leaves room to oppose drag throughout the accelerating segment.
        double force=.5*a.s.force, torque=force*a.s.arm;
        double peak=std::min({cruise,std::sqrt(10*force/a.s.kg),a.s.power/(2*force)});
        double spin=angle>0 ? std::min(std::sqrt(angle*torque/a.s.inertia),a.s.power/(2*torque)) : 0.;
        double seconds=10/peak+peak*a.s.kg/force;
        double cost=.5*a.s.kg*peak*peak + a.s.drag*peak*(peak+.25)*10 + .5*a.s.kg*peak;
        if(angle>0) {
            seconds+=angle/spin+spin*a.s.inertia/torque;
            cost+=.5*a.s.inertia*spin*spin + .5*a.s.inertia*spin/a.s.arm
                  + a.s.drag*std::pow(a.s.arm,3)*spin*spin*angle;
        }
        Count bill=uj(cost/efficiency);
        if(seconds>round_s || a.b.charge_uJ<bill) return;
        spend(a,bill); a.patch=p; a.bearing=d; a.free_s-=seconds;
    }
    void ingest(Animal& a,int g,Count e,bool plant) {
        auto& b=a.b;
        const Count absorbed=e*84/100;
        Count available=b.charge_uJ+absorbed;
        // A quarter-charge buffer is always reserved before binding new tissue.
        Count buffer=capacity(b.grams,b.allocation)/4;
        int build=std::min<Count>(g*4/5,std::max<Count>(0,available-buffer)/tissue_energy);
        int to_adult=std::max(0,int(std::lround(1000*b.allocation.adult_kg))-b.grams);
        int to_birth=std::max(0,int(std::ceil(b.allocation.adult_kg*350))-b.brood_g);
        build=std::min(build,to_adult+to_birth);
        int grow=std::min(build,to_adult);
        b.grams+=grow; b.brood_g+=build-grow;
        if(renewal_window()) {
            if(plant) { renewal.plant_bound+=build; renewal.plant_in+=g; }
            else { renewal.meat_bound+=build; renewal.meat_in+=g; }
        }
        env[a.patch].flux.mineral_g+=g-build;
        available-=build*tissue_energy;
        b.charge_uJ=std::min(available,capacity(b.grams,b.allocation));
        heat+=(e-absorbed)+(available-b.charge_uJ);
        if(plant) {
            eaten_plant+=g; a.plant_trace+=double(e)/per_joule;
            a.forage[env[a.patch].kind]+=g;
        } else { eaten_meat+=g; a.meat_trace+=double(e)/per_joule; }
        if(build) a.s=express(b,common_motor);
    }
    void eat_dead(Animal& a,CarcassPoolV2& c,int limit) {
        int g=std::min(limit,c.grams);
        if(g<=0) return;
        Count e=g==c.grams?c.energy_uJ:portion(c.energy_uJ,c.grams,g);
        c.grams-=g; c.energy_uJ-=e;
        if(c.killer==a.id) own_kill+=g; else scavenged+=g;
        a.locked=c.grams?c.id:-1;
        ingest(a,g,e,false);
    }
    void feed(Animal& a,Random& r) {
        auto& p=env[a.patch];
        const auto& genome=a.b.allocation;
        const double veg_rate=oral_rate(a.s,genome,p.resistance,true);
        const int leaves=p.flux.plant_g-basal_mat_g;
        // Leaf discovery depends on exposed mass, local cover and swept visual width.
        const double swept_width=std::sqrt(a.s.aperture_m2/.0004)*(1-p.cover);
        const double exposure=2*swept_width*.30*a.s.terminal*leaves/100.;
        const double accessible=veg_rate>0 && exposure>0 ? 1/(1/veg_rate+1/exposure) : 0.;
        int veg=a.s.width<=p.clearance ? std::min(leaves,int(a.free_s*accessible)) : 0;
        const double cruise=.30*a.s.terminal;
        const double survey_W=a.s.drag*cruise*cruise*(cruise+.25)/efficiency;
        const double start_J=(.5*a.s.kg*cruise*cruise+.5*a.s.kg*cruise)/efficiency;
        if(veg>0) {
            double payable=std::max(0.,double(a.b.charge_uJ)/per_joule-start_J);
            if(survey_W>0 && payable*exposure/survey_W<veg) veg=int(payable*exposure/survey_W);
        }
        // Carcasses preserve identity and local access. Another mouth can scavenge the same object.
        int carc=-1;
        if(!p.carrion.empty()) {
            int start=r.index(int(p.carrion.size()));
            for(size_t k=0;k<p.carrion.size();++k) {
                int i=p.carrion[(start+k)%p.carrion.size()];
                if(dead[i].grams>0 && (carc<0 || dead[i].id==a.locked)) carc=i;
                if(carc>=0 && (a.locked<0 || dead[carc].id==a.locked)) break;
            }
        }
        if(carc<0 || dead[carc].id!=a.locked) a.locked=-1;
        const double meat_rate=oral_rate(a.s,genome,65.,false);
        const int meat=int(a.free_s*meat_rate);
        if(carc>=0 && !plants_only) {
            const auto& c=dead[carc];
            int carcass_bite=int(a.free_s*oral_rate(a.s,genome,c.surface_N_m,false));
            double carrion_value=double(c.energy_uJ)/c.grams*std::min(c.grams,carcass_bite);
            if(carcass_bite>0 && (a.locked>=0 || carrion_value>veg*double(plant_energy))) {
                if(a.id==c.killer) ++mouth_rounds;
                eat_dead(a,dead[carc],carcass_bite); return;
            }
        }
        a.locked=-1;
        // A blind encounter in this local patch. The same contact/handling decision applies to all.
        if(cruise>0 && !plants_only && meat*tissue_energy>veg*plant_energy && p.animals.size()>1) {
            auto& t=animals[p.animals[r.index(int(p.animals.size()))]];
            double range=17*std::sqrt(a.s.aperture_m2/.0004); // open visual range in m
            double path=std::min(4.3,cruise*a.free_s);
            Count survey=uj(start_J+survey_W*path/cruise);
            if(a.b.charge_uJ<survey) path=0;
            else { spend(a,survey); a.free_s-=path/cruise; }
            double detect=-std::expm1(-2*range*path*(1-p.cover)*(1-p.cover)/100.);
            double escape=t.s.terminal/(a.s.terminal+.01);
            double contact=detect/(1+escape*escape);
            if(t.id!=a.id && t.b.grams && r.u()<contact) {
                const double resistance=65+50000*t.s.shell_m;
                const double penetration=a.s.line_load>resistance?1-resistance/a.s.line_load:0.;
                const double bite_work=std::min(4.*a.b.allocation.f[jaw]*a.b.grams*.001*a.free_s,
                                               .20*a.b.charge_uJ/per_joule);
                spend(a,uj(bite_work/efficiency)); ++bites;
                t.wound+=bite_work*penetration;
                if(t.wound>=19*t.s.kg) {
                    die(t,a.id); ++kills; ++a.kills;
                    if(instant) { eat_dead(a,dead.back(),dead.back().grams); a.locked=-1; }
                    else a.locked=dead.back().id;
                }
                return;
            }
        }
        if(veg>0) {
            veg=std::min(veg,int(a.free_s*accessible));
            // Survey time is g / exposure. Bring a searching animal to rest before the bite.
            if(veg<=0 || a.b.charge_uJ<uj(start_J+survey_W*veg/exposure)) return;
            spend(a,uj(start_J+survey_W*veg/exposure));
            if(abrasive) {
                // Crack work = line resistance times cut area. A 0.6 mm chip
                // at 1,000 kg/m3 exposes 1/600 square metres per gram.
                const double fracture=veg*p.resistance/600.;
                const Count bill=uj(fracture/efficiency);
                if(a.b.charge_uJ<bill) return;
                spend(a,bill);
                a.wound+=fracture*std::max(0.,1-(65+50000*a.s.shell_m)/p.resistance);
            }
            p.flux.plant_g-=veg; ingest(a,veg,veg*plant_energy,true);
            if(abrasive && a.wound>=19*a.s.kg) { die(a,-1); ++material_deaths; }
            if(unlimited) {
                // External demand-fed control. Replace all harvested green material and book both imports.
                p.flux.plant_g+=veg; imported_g+=veg; imported_e+=veg*plant_energy;
            }
        }
    }
    void reproduce(Animal& a,Random& r,std::vector<Animal>& newborn) {
        int embryo=int(std::ceil(a.b.allocation.adult_kg*350));
        if(a.b.brood_g<embryo) return;
        Genome g=a.b.allocation;
        g.adult_kg=std::clamp(g.adult_kg*std::exp(.20*r.symmetric()),.5,85.);
        for(auto& f:g.f) f*=std::exp(.24*r.symmetric());
        allocate(g.f);
        g.fibre=1/(1+std::exp(-std::log(g.fibre/(1-g.fibre))-.42*r.symmetric()));
        const Count provision=capacity(embryo,g)/4;
        if(a.b.charge_uJ<provision) return;
        a.b.brood_g-=embryo; a.b.charge_uJ-=provision;
        BodyBudgetV2 child{embryo,provision,0,g};
        newborn.push_back({child,express(child,common_motor),next_id++,a.patch,0,
                           life_rounds(r),a.generation+1});
        a.s=express(a.b,common_motor); ++births;
        if(a.meat_trace>2*a.plant_trace && a.kills>0) ++predator_births;
    }
    Stats census() const {
        Stats s{int(animals.size())};
        for(const auto& a:animals) {
            if(a.plant_trace+a.meat_trace<.001) ++s.unfed;
            else if(a.plant_trace>2*a.meat_trace) ++s.plant;
            else if(a.meat_trace>2*a.plant_trace) ++s.animal;
            else ++s.mixed;
            s.killers+=a.kills>0; s.founders+=a.generation==0;
            s.max_gen=std::max(s.max_gen,a.generation);
        }
        for(const auto& p:env) s.plant_g+=p.flux.plant_g;
        for(const auto& c:dead) s.carrion_g+=c.grams;
        return s;
    }
    void advance() {
        ++tick; resources();
        for(size_t i=0;i<animals.size();++i) {
            auto& a=animals[i]; Random r{mix(uint64_t(seed)*1000000007+uint64_t(tick)*1000003+a.id)};
            a.plant_trace*=.92004441463; a.meat_trace*=.92004441463;
            for(double& v:a.forage) v*=.92004441463;
            if(++a.age>=a.lifespan) { die(a,-1); ++natural; continue; }
            // Tissue repairs consume real reserve in proportion to healed fracture work.
            double repair=std::min(.08*a.wound,a.b.charge_uJ*.05/per_joule);
            spend(a,uj(repair)); a.wound-=repair;
            if(!spend(a,uj(round_s*a.s.basal))) { die(a,-1); ++starved; continue; }
            a.free_s=round_s; walk(a,r); env[a.patch].animals.push_back(int(i));
        }
        roster.resize(animals.size()); std::iota(roster.begin(),roster.end(),0);
        Random order{mix(uint64_t(seed)+uint64_t(tick)*86411)};
        for(int i=int(roster.size())-1;i>0;--i) std::swap(roster[i],roster[order.index(i+1)]);
        std::vector<Animal> newborn;
        for(int i:roster) {
            auto& a=animals[i]; if(!a.b.grams) continue;
            Random r{mix(uint64_t(seed)*14983+uint64_t(tick)*390001+a.id*31ULL)};
            feed(a,r); if(a.b.grams) reproduce(a,r,newborn);
        }
        std::erase_if(animals,[](const auto& a){return a.b.grams==0;});
        animals.insert(animals.end(),newborn.begin(),newborn.end());
        std::erase_if(dead,[](const auto& c){return c.grams==0;});
        audit(); trace.push_back(census());
        if(tick==12) {
            for(const auto& a:animals) if(a.generation==0) founder_sample.push_back(a);
        }
        if(tick==360) { late_mouth=mouth_rounds; old_death_equiv=animal_death_equiv; late_wear=natural; late_starved=starved; second_meals=eaten_meat; second_kills=kills; second_births=predator_births; }
    }
    static void print_morphs(const std::vector<Animal>& sample) {
        bool first=true;
        for(const auto& a:sample) {
            if(!first) std::cout<<',';
            first=false;
            int k=int(std::max_element(a.forage.begin(),a.forage.end())-a.forage.begin());
            if(a.forage[k]<1 || a.meat_trace>a.plant_trace) k=-1;
            std::cout<<'['<<a.b.allocation.adult_kg<<','<<a.b.allocation.f[muscle]<<','
                     <<a.b.allocation.f[shell]<<','<<a.s.terminal<<','<<k<<','<<a.generation<<','
                     <<a.b.allocation.f[jaw]<<','<<a.b.allocation.fibre<<','<<a.b.allocation.f[gut]
                     <<','<<a.b.allocation.f[eye]<<','<<a.b.allocation.f[reserve]<<']';
        }
    }
    void print() const {
        std::cout<<"{\"seed\":"<<seed<<",\"arm\":\""<<arm<<"\",\"trace\":[";
        for(size_t i=0;i<trace.size();++i) {
            const auto& s=trace[i];
            if(i) std::cout<<',';
            std::cout<<'['<<s.n<<','<<s.plant<<','<<s.mixed<<','<<s.animal<<','<<s.unfed
                     <<','<<s.killers<<','<<s.founders<<','<<s.max_gen<<','<<s.plant_g<<','<<s.carrion_g<<']';
        }
        std::cout<<"],\"adults\":[";
        print_morphs(animals);
        std::cout<<"],\"founder_sample\":[";
        print_morphs(founder_sample);
        std::cout<<"],\"renewal\":["<<renewal.primary<<','<<renewal.plant_in<<','<<renewal.meat_in
                 <<','<<renewal.plant_bound<<','<<renewal.meat_bound<<','<<renewal.dead_g<<','
                 <<renewal.deaths<<','<<renewal.age<<"],\"kills\":"<<kills<<",\"attempts\":"<<bites<<",\"births\":"<<births
                 <<",\"predator_births\":"<<predator_births<<",\"starved\":"<<starved
                 <<",\"material_deaths\":"<<material_deaths<<",\"natural_deaths\":"<<natural<<",\"fixed_g\":"<<grown<<",\"litter_g\":"<<litter
                 <<",\"plant_eaten_g\":"<<eaten_plant<<",\"animal_eaten_g\":"<<eaten_meat
                 <<",\"own_kill_g\":"<<own_kill<<",\"scavenged_g\":"<<scavenged
                 <<",\"late_kills\":"<<kills-second_kills<<",\"late_predator_births\":"<<predator_births-second_births
                 <<",\"late_animal_eaten_g\":"<<eaten_meat-second_meals
                 <<",\"late_own_mouth_rounds\":"<<mouth_rounds-late_mouth
                 <<",\"late_C_deaths\":"<<animal_death_equiv-old_death_equiv<<",\"late_wear_deaths\":"<<natural-late_wear<<",\"late_starved\":"<<starved-late_starved
                 <<",\"imported_energy_uJ\":"<<imported_e<<",\"imported_g\":"<<imported_g<<",\"matter_error_g\":"<<matter_residual
                 <<",\"energy_error_uJ\":"<<energy_residual<<"}\n";
    }
};
} // namespace

#include "bench.inc"

#ifndef BIO_NO_MAIN
int main(int argc,char** argv) {
    if(argc==4 && std::string(argv[1])=="bench") {
        benchmark(std::atoi(argv[2]),std::atoi(argv[3])); return 0;
    }
    if(argc==2 && std::string(argv[1])=="fixtures") { fixtures(); return 0; }
    if(argc!=5 && argc!=6) return 2;
    World world(std::atoi(argv[2]),argv[1],std::atoi(argv[4]),argc==6?std::stod(argv[5]):2.9);
    for(int i=0;i<std::atoi(argv[3]);++i) world.advance();
    world.print();
}
#endif
