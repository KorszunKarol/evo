// Included after the production AffinityBrain and RawOpticsV1 implementations by poc.py.
#include <bit>
#include <cassert>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <omp.h>
#include <string>
#include <vector>

namespace arena {
using namespace evolution::genetics;
using namespace evolution::sim;
using Genome = evolution::genome::AffinityBrainT;
using Input = std::array<float, kBilateralInputCount>;
using Output = std::array<float, 8>;
constexpr int side = 8, cells = side * side, capacity = 64, initial = 56;
constexpr int ticks = 108, generations = 24, egg = 100;
constexpr double dt = 1.0 / 60, pi = std::numbers::pi;
constexpr OpticalRgb ground{.12,.36,.12}, leaf{.12,.70,.12}, corpse{.35,.09,.06};
enum class Lesion { intact, direction, scent, receipt, founder, founder_direction, freeze, spin, eta, curl, intake };
thread_local bool abundant = false;
struct Patch {
    int food{}, carrion{}, last_killer{-1};
    bool rooted{};
    std::array<float, 6> odor{};
};
struct Animal {
    Genome gene;
    CompiledAffinityBrain net;
    AffinityBrainState state{};
    Input in{};
    Output out{};
    std::array<OpticalRgb, 4> last_ray{};
    std::array<float, 4> background{};
    bool adapted{}, carn{}, purchase{}, plant_lock{};
    int lineage{}, energy{egg}, health{3}, strike{-1}, killed_by{-1};
    int food_cell{-1}, corpse_cell{-1}, neighbor{-1}, patch_time{}, previous_patch{-1};
    double x{}, y{}, angle{}, speed{}, turn{}, recent_plant{}, recent_meat{};
    double origin_x{}, origin_y{}, path{};
};
struct Visit {
    int patch{-1}, entry{}, time{}, food{};
    std::array<int,60> recent{};
};
struct Counts {
    long plant{}, meat{}, own{}, kills{}, false_attack{}, corpse_ticks{}, live_ticks{}, live_attack{};
    long births{}, deaths{}, attached{}, advancing{}, time_alive{}, wall{}, exits{}, exit_depleted{};
    double path{}, displacement{};
};
using Cohort = std::vector<Animal>;
struct World {
    std::array<Patch, cells> field{};
    std::array<std::array<int, 4>, cells> visible{};
    std::array<int, cells> occupancy{};
    long long solar{100000000}, soil{100000000}, heat{}, initial_energy{}, initial_matter{};
    unsigned long long hash{1469598103934665603ULL};
    int seed{}, arm{}, workers{}, tick{}, min_count{capacity}, max_count{};
    long clipped{};
    Cohort animals;
    Counts count{};
    bool record_visits{};
    std::array<Visit,capacity> visits{};
    std::vector<std::array<int,4>> closed;
    int herb_time{}, herb_food{}, extinct_round{};
};
int cell(double x, double y) { return static_cast<int>(y) * side + static_cast<int>(x); }
double bound(double x) { return std::clamp(x, .00001, side-.00001); }
float unit(double v) { return std::clamp(v, 0.0, 1.0); }
unsigned long long key(int seed, int a, int b, int c) {
    return derive_seed(seed, static_cast<uint64_t>(a)*0x9e3779b97f4a7c15ULL, b, c);
}
void digest(World& w, unsigned long long word) {
    w.hash = (w.hash ^ word) * 1099511628211ULL;
}
void compile(Animal& a, bool curl = true) {
    a.net = CompileFromView(ViewFrom(a.gene), curl);
}
void reset_body(Animal& a, Pcg32& rng, double x, double y) {
    a.x = a.origin_x = bound(x); a.y = a.origin_y = bound(y);
    a.angle = rng.uniform(-pi, pi);
    a.speed = a.turn = a.path = a.recent_plant = a.recent_meat = 0;
    a.energy = egg; a.health = 3; a.strike = a.killed_by = -1; a.purchase = a.plant_lock = false;
    a.patch_time = 0; a.previous_patch = -1;
    a.food_cell = a.corpse_cell = a.neighbor = -1;
    a.state = {}; a.in = {}; a.out = {}; a.last_ray.fill(ground);
    a.adapted = false; a.background.fill(0);
}
void initialize(World& w, int seed, int arm, int workers, const Cohort* cohort = nullptr) {
    w.seed = seed; w.arm = arm; w.workers = workers;
    Pcg32 terrain(key(seed, 0, 1, 0));
    for (auto& p : w.field) {
        p.rooted = terrain.next_unit() < (abundant ? .75 : .35);
        p.food = p.rooted ? 400 : 0;
        p.carrion = terrain.next_unit() < .08 ? 130 : 0;
    }
    int n = cohort ? static_cast<int>(cohort->size()) : initial;
    w.animals.reserve(capacity);
    for (int i = 0; i < n; ++i) {
        Animal a;
        Pcg32 rng(key(seed, i, 2, 0));
        if (cohort) {
            a.gene = (*cohort)[i].gene; a.carn = (*cohort)[i].carn; a.lineage = (*cohort)[i].lineage;
        } else {
            a.lineage = i; a.carn = (i % 4 == 0);
            a.gene = CreateFounderAffinityBrain(rng, false, a.carn);
            if (arm & 1) {
                a.gene.input_count = 43;
                a.gene.in_tx.resize(43*8, 0);
            }
        }
        compile(a);
        Pcg32 position(key(seed, i, 3, 0));
        const double x = position.uniform(0, side), y = position.uniform(0, side);
        reset_body(a, position, x, y);
        w.animals.push_back(std::move(a));
    }
    long stored = n*egg;
    for (auto& p : w.field) stored += p.food + p.carrion;
    w.initial_energy = w.solar + stored; w.initial_matter = w.soil + stored;
}
void audit(World& w) {
    long stored = 0;
    for (const auto& a : w.animals) { assert(a.energy >= 0); stored += a.energy; }
    for (const auto& p : w.field) { assert(p.food >= 0 && p.carrion >= 0); stored += p.food + p.carrion; }
    assert(w.solar >= 0 && w.soil >= 0);
    assert(w.initial_energy == w.solar + w.heat + stored);
    assert(w.initial_matter == w.soil + stored);
}
void burn(World& w, Animal& a, int requested) {
    int paid = std::min(a.energy, requested);
    a.energy -= paid; w.heat += paid; w.soil += paid;
}
void prepare(World& w) {
    w.occupancy.fill(0);
    std::array<std::array<float,6>,cells> source{};
    for (int i = 0; i < static_cast<int>(w.animals.size()); ++i) {
        auto& a = w.animals[i];
        if (a.health <= 0 || !a.energy) continue;
        int k = cell(a.x,a.y), n = w.occupancy[k];
        if (n < 4) w.visible[k][w.occupancy[k]++] = i;
        else ++w.clipped;
        const double total = a.recent_plant + a.recent_meat;
        const float meat = total > 1e-8 ? a.recent_meat/total : .5;
        auto& s = source[k];
        s[0] += .025f*(1-meat); s[1] += .025f*meat;
        s[2] += .003f*(1-meat); s[3] += .003f*meat;
        s[4] += .003f*std::max(0.f,a.out[6]); s[5] += .003f*std::max(0.f,a.out[7]);
    }
    for (int k=0; k<cells; ++k) source[k][3] += .000012f*w.field[k].carrion;
    std::array<std::array<float,6>,cells> next{};
    for (int k=0; k<cells; ++k) {
        const auto& p = w.field[k];
        for (int j=0;j<6;++j) {
            float v = .97f*p.odor[j];
            if (j>=2) {
                // Advection to +x, diffusion, loss; walls absorb outflow.
                v = .74f*p.odor[j];
                if (k%side) v += .12f*w.field[k-1].odor[j];
                if (k%side < side-1) v += .025f*w.field[k+1].odor[j];
                if (k>=side) v += .025f*w.field[k-side].odor[j];
                if (k<cells-side) v += .025f*w.field[k+side].odor[j];
            }
            next[k][j] = v + source[k][j];
        }
    }
    for(int k=0;k<cells;++k) w.field[k].odor = next[k];
}
std::array<float,6> nostril(const World& w, double x, double y) {
    x = std::clamp(x-.5,0.0,side-1.000001); y = std::clamp(y-.5,0.0,side-1.000001);
    int k = cell(x,y); double u=x-int(x), v=y-int(y);
    std::array<float,6> out{};
    for(int j=0;j<6;++j)
        out[j] = (1-v)*((1-u)*w.field[k].odor[j]+u*w.field[k+1].odor[j])
                 + v*((1-u)*w.field[k+side].odor[j]+u*w.field[k+side+1].odor[j]);
    return out;
}
void gather(World& w, int i, Lesion lesion) {
    auto& a = w.animals[i]; if (a.health<=0 || !a.energy) return;
    auto& in=a.in; in.fill(0);
    const double fx=std::cos(a.angle), fy=std::sin(a.angle);
    in[0]=unit(a.energy/400.); in[1]=1; in[2]=1-a.health/3.f;
    auto trace=[](float value,float delta) {
        return std::min(1.f, value*DeterministicExpNeg(.05f/2)+(delta>.002f?delta*8:0));
    };
    auto& st=a.state;
    st.intake_trace=trace(st.intake_trace,st.last_energy_frac<0?0:in[0]-st.last_energy_frac);
    st.pain_trace=trace(st.pain_trace,st.last_health_frac<0?0:st.last_health_frac-(1-in[2]));
    st.last_energy_frac=in[0]; st.last_health_frac=1-in[2]; in[3]=st.pain_trace; in[4]=st.intake_trace;
    if(lesion==Lesion::intake) in[4]=0;
    in[5]=unit(a.energy/double(egg)); in[6]=unit(a.speed/3); in[7]=a.turn;
    for(int s=0;s<2;++s) {
        double offset = s==0 ? .22 : -.22;
        double x=a.x+.33*fx-offset*fy, y=a.y+.33*fy+offset*fx;
        in[8+s]=unit((.45-std::min({x,y,side-x,side-y}))/.45);
    }
    a.food_cell=a.corpse_cell=a.neighbor=-1;
    double best_plant=.73*.73, best_corpse=.62*.62, best_body=.53*.53;
    std::array<double,4> depth{3,3,3,3}, coverage{};
    std::array<OpticalRgb,4> color; color.fill(ground);
    auto project=[&](double dx,double dy,double d2,double radius,const OpticalRgb& rgb) {
        if (d2>2.5*2.5) return;
        const double front=fx*dx+fy*dy, lateral=fx*dy-fy*dx;
        // Four fixed rays, symmetric about the nose, clipped to the front hemisphere.
        constexpr std::array<double,4> forward{.383,.924,.924,.383};
        constexpr std::array<double,4> left{-.924,-.383,.383,.924};
        for(int r=0;r<4;++r) {
            double along=front*forward[r]+lateral*left[r];
            double offset=std::abs(lateral*forward[r]-front*left[r]);
            if(along<0 || along>=depth[r] || offset>radius+.2*along) continue;
            depth[r]=along; coverage[r]=unit((radius+.2*along-offset)/(.1+.4*along)); color[r]=rgb;
        }
    };
    for(int y=std::max(0,int(a.y)-1);y<=std::min(side-1,int(a.y)+1);++y)
        for(int x=std::max(0,int(a.x)-1);x<=std::min(side-1,int(a.x)+1);++x) {
            const int k=y*side+x; const auto& p=w.field[k];
            double dx=x+.5-a.x, dy=y+.5-a.y, d2=dx*dx+dy*dy;
            if(p.food>0) {
                if(d2<best_plant) {best_plant=d2; a.food_cell=k;}
                project(dx,dy,d2,.45,leaf);
            }
            if(p.carrion>0) {
                if(d2<best_corpse) {best_corpse=d2; a.corpse_cell=k;}
                project(dx,dy,d2,.28,corpse);
            }
            for(int j=0;j<w.occupancy[k];++j) {
                int id=w.visible[k][j]; if(id==i) continue;
                const auto& other=w.animals[id];
                dx=other.x-a.x; dy=other.y-a.y; d2=dx*dx+dy*dy;
                if(d2<best_body) {best_body=d2; a.neighbor=id;}
                // Pigment tracks founder identity independently of guild.
                double pigment=((other.lineage*17)%41)/40.;
                project(dx,dy,d2,.22,{.12+.64*pigment,.25,.76-.64*pigment});
            }
        }
    in[10]=a.food_cell>=0; in[41]=a.neighbor>=0 || a.corpse_cell>=0;
    BilateralOpticalPorts pools{};
    for(int r=0;r<4;++r) {
        OpticalFootprintV1 f{color[r],color[r],ground,a.last_ray[r],coverage[r],.25};
        pool_optical_ray(pools,expose(f,.5,optical_tickets(key(w.seed,i,5,0),w.tick,std::min(r,3-r))),r,4);
        a.last_ray[r]=f.first_radiance();
    }
    for(int band=0;band<6;++band) for(int s=0;s<2;++s)
        in[12+2*band+s]=pools[s][band]*(band<3?1.f:1.f/255);
    auto l=nostril(w,a.x-.15*fy,a.y+.15*fx), r=nostril(w,a.x+.15*fy,a.y-.15*fx);
    for(int j=0;j<6;++j) {
        float left, right;
        if(j<2) {
            auto response=[](float c){return unit(std::log1p(std::max(0.,double(c)-.0538198*.6/3)/(.0322919/3))
                                      /std::log1p(.322919/.0322919));};
            left=response(l[j]); right=response(r[j]);
            float contrast=1.5f*(left-right)/(left+right+.02f);
            left=unit(left+contrast); right=unit(right-contrast);
        } else {
            constexpr double eps=.00144815*.6;
            double mean=.5*(double(l[j])+r[j]);
            float& m=a.background[j-2]; if(!a.adapted) m=mean;
            // Equivalent to .5*(1+tanh(log((c+eps)/(m+eps)))).
            auto fold=[&](float c){double n=c+eps,b=m+eps; return n*n/(n*n+b*b);};
            left=std::max(l[j],r[j])>eps?fold(l[j]):0;
            right=std::max(l[j],r[j])>eps?fold(r[j]):0;
            m+=(-std::expm1(-.05/1.5))*(mean-m);
        }
        in[27+2*j]=left; in[28+2*j]=right;
    }
    a.adapted=true; in[39]=fx/3; in[40]=-fy/3;
    in[42]=(w.arm&1) && w.arm!=5 && a.purchase && lesion!=Lesion::receipt;
    // Within-animal direction blind, preserving bilateral means, touch, and time histories.
    if(lesion==Lesion::direction || lesion==Lesion::founder_direction || lesion==Lesion::scent) {
        auto blind=[&](int port){in[port]=in[port+1]=.5f*(in[port]+in[port+1]);};
        for(int port=27;port<39;port+=2) blind(port);
        if(lesion!=Lesion::scent) {
            for(int port=12;port<24;port+=2) blind(port);
            in[40]=0;
        }
    }
    StepAffinityBrain(a.net,st,in,.05f,a.out,true);
}
void deposit(World& w, Animal& a, int killer) {
    auto& p=w.field[cell(a.x,a.y)];
    if(a.energy) {
        if(!p.carrion) p.last_killer=killer;
        else if(p.last_killer!=killer) p.last_killer=-1; // mixed deposits are unattributable
        p.carrion+=a.energy; a.energy=0;
    }
}
int identity(const World& w,int i) {return (w.tick/ticks)*capacity+i;}
void live_step(World& w, int i, Lesion lesion) {
    Animal& a=w.animals[i];
    if(a.health<=0 || a.energy<=0) return;
    double throttle=.5*(a.out[0]+1), brake=unit(a.out[2]), turn=a.out[1];
    if(lesion==Lesion::freeze) {throttle=0; turn=0;}
    if(lesion==Lesion::spin) {turn=(i%2?1:-1);}
    a.turn=turn;
    a.angle+=4*dt*turn;
    a.speed+=(3*throttle*(1-.5*brake)-a.speed)*(-std::expm1(-dt/.12));
    double x=bound(a.x+dt*a.speed*std::cos(a.angle)), y=bound(a.y+dt*a.speed*std::sin(a.angle));
    double ds=std::hypot(x-a.x,y-a.y);
    a.x=x; a.y=y; a.path+=ds; w.count.path+=ds;
    ++w.count.time_alive; w.count.advancing+=ds>.001;
    w.count.wall+=std::min({x,y,side-x,side-y})<.3;
    auto near_cell=[&](int k,double reach) {
        if(k<0) return false;
        double dx=k%side+.5-x,dy=k/side+.5-y;
        return dx*dx+dy*dy<=reach*reach;
    };
    bool at_corpse=near_cell(a.corpse_cell,.62) && w.field[a.corpse_cell].carrion>0;
    bool at_plant=near_cell(a.food_cell,.73) && w.field[a.food_cell].food>0;
    bool live=false;
    if(a.neighbor>=0) {
        const auto& other=w.animals[a.neighbor];
        double dx=other.x-x,dy=other.y-y;
        live=other.health>0 && other.energy>0 && dx*dx+dy*dy<.53*.53;
    }
    if(a.previous_patch>=0 && (!at_plant || a.food_cell!=a.previous_patch)) {
        ++w.count.exits; w.count.exit_depleted+=w.field[a.previous_patch].food==0;
    }
    a.previous_patch=at_plant?a.food_cell:-1;
    const bool eat=a.out[3]>0, attack=a.out[4]>0;
    if(at_corpse && !live) {++w.count.corpse_ticks; w.count.false_attack+=attack;}
    if(live) {++w.count.live_ticks; w.count.live_attack+=attack;}
    int plant_bite=0, entry=at_plant?w.field[a.food_cell].food:0;
    a.purchase=false;
    a.recent_plant*=.985; a.recent_meat*=.985;
    bool corpse_available=!a.plant_lock && a.strike<0;
    a.plant_lock=false;
    if(eat && at_corpse && corpse_available && a.energy<400) {
        Patch& p=w.field[a.corpse_cell]; int q=std::min({a.carn?9:2,p.carrion,400-a.energy});
        p.carrion-=q; a.energy+=q; w.count.meat+=q; a.recent_meat+=q;
        if(p.last_killer==identity(w,i)) w.count.own+=q;
        a.purchase=true; a.strike=-1;
    } else if(attack && live) {
        a.strike=a.neighbor;
        if(w.tick%8==0) {
            Animal& other=w.animals[a.neighbor];
            burn(w,a,2);
            if(--other.health==0) {
                ++w.count.kills; other.killed_by=identity(w,i);
                deposit(w,other,other.killed_by); a.strike=-1;
            }
        }
    } else if(eat && at_plant && a.energy<400) {
        Patch& p=w.field[a.food_cell]; int q=std::min({a.carn?2:8,p.food,400-a.energy});
        p.food-=q; a.energy+=q; w.count.plant+=q; a.recent_plant+=q; plant_bite=q;
        a.purchase=a.plant_lock=true; a.strike=-1;
    } else a.strike=-1;
    if(w.record_visits && !a.carn) {
        auto& v=w.visits[i]; int k=at_plant?a.food_cell:-1;
        if(v.patch!=k) {
            if(v.patch>=0 && v.time>=60) {
                int last=0; for(int q:v.recent) last+=q;
                w.closed.push_back({v.entry,v.time,v.food,last});
            }
            v={}; v.patch=k; v.entry=entry;
        }
        if(k>=0) {v.recent[v.time%60]=plant_bite; ++v.time; v.food+=plant_bite;}
        ++w.herb_time; w.herb_food+=plant_bite;
    }
    w.count.attached+=a.purchase;
    if(w.tick%6==0) {
        // Paid locomotion, neural wiring, signals and basal maintenance.
        int cost=1+static_cast<int>(2*throttle+std::abs(turn)+std::max(0.f,a.out[6])+std::max(0.f,a.out[7]));
        cost+=a.net.edges.size()/80;
        burn(w,a,cost);
    }
}
void season(World& w, Lesion lesion,int duration=ticks) {
    for(int t=0;t<duration;++t,++w.tick) {
        if(w.tick%3==0) {
            prepare(w);
            const int n=w.animals.size();
            #pragma omp parallel for if(w.workers>1) num_threads(w.workers) schedule(static, 8)
            for(int i=0;i<n;++i) gather(w,i,lesion);
            for(const auto& a:w.animals) {
                for(float value:a.state.x) digest(w,std::bit_cast<uint32_t>(value));
                for(const auto* v:{&a.state.elig,&a.state.v})
                    for(float value:*v) digest(w,std::bit_cast<uint32_t>(value));
                for(float value:a.state.mod) digest(w,std::bit_cast<uint32_t>(value));
            }
        }
        for(auto& p:w.field) {
            if(p.rooted) {
                int grow=std::min<long long>({2,400-p.food,w.solar,w.soil});
                w.solar-=grow; w.soil-=grow; p.food+=grow;
            }
            if(w.tick%24==0 && p.carrion) {
                int decay=(p.carrion+31)/32; p.carrion-=decay; w.heat+=decay; w.soil+=decay;
            }
        }
        for(int i=0;i<int(w.animals.size());++i) live_step(w,i,lesion);
        audit(w);
        digest(w,w.solar); digest(w,w.soil); digest(w,w.heat);
        for(const auto& p:w.field) {
            digest(w,p.food); digest(w,p.carrion); digest(w,p.last_killer);
        }
        for(const auto& a:w.animals) {
            digest(w,std::bit_cast<uint64_t>(a.x)); digest(w,std::bit_cast<uint64_t>(a.y));
            digest(w,std::bit_cast<uint64_t>(a.angle)); digest(w,a.energy); digest(w,a.health);
            digest(w,a.purchase); digest(w,a.plant_lock); digest(w,a.strike);
        }
    }
    for(auto& a:w.animals) {
        w.count.displacement+=std::hypot(a.x-a.origin_x,a.y-a.origin_y);
        digest(w,std::bit_cast<uint64_t>(a.x)); digest(w,std::bit_cast<uint64_t>(a.y));
        digest(w,a.energy); digest(w,a.health); digest(w,a.lineage);
    }
}
void reproduce(World& w, bool mutate) {
    int generation=w.tick/ticks;
    Cohort young; young.reserve(capacity);
    struct Brood {int parent, serial; uint64_t draw;};
    std::array<Brood,capacity> nursery{};
    for(auto& b:nursery) b.parent=-1;
    for(int i=0;i<int(w.animals.size());++i) {
        auto& a=w.animals[i];
        if(a.health<=0 || a.out[5]<=0) continue;
        for(int j=0;j<a.energy/egg;++j) {
            auto ticket=key(w.seed,generation,i+31,j+905);
            int nest=ticket%capacity;
            if(nursery[nest].parent<0 || ticket<nursery[nest].draw)
                nursery[nest]={i,j,ticket};
        }
    }
    for(auto& b:nursery) {
        if(b.parent<0) continue;
        auto& parent=w.animals[b.parent];
        Animal child;
        child.gene=parent.gene; child.lineage=parent.lineage; child.carn=parent.carn;
        Pcg32 mutation(key(w.seed,generation,b.parent+717,b.serial));
        if(mutate) MutateAffinityBrain(child.gene,1,1,mutation);
        compile(child);
        Pcg32 dispersal(b.draw);
        double x=parent.x+dispersal.normal(0,.9), y=parent.y+dispersal.normal(0,.9);
        reset_body(child,dispersal,x,y);
        parent.energy-=egg; young.push_back(std::move(child));
    }
    for(auto& a:w.animals) deposit(w,a,-1);
    w.count.births+=young.size(); w.count.deaths+=w.animals.size();
    w.animals.swap(young); audit(w);
    if(w.animals.empty() && !w.extinct_round) w.extinct_round=generation;
    w.min_count=std::min(w.min_count,int(w.animals.size()));
    w.max_count=std::max(w.max_count,int(w.animals.size()));
}
void summarize(const World& w,const std::string& run,int starting) {
    const auto& c=w.count;
    std::cout<<"{\"run\":\""<<run<<"\",\"start\":"<<starting<<",\"end\":"<<w.animals.size()
             <<",\"extinct_round\":"<<w.extinct_round<<",\"births\":"<<c.births<<",\"min\":"<<w.min_count<<",\"max\":"<<w.max_count
             <<",\"plant\":"<<c.plant<<",\"meat\":"<<c.meat<<",\"kills\":"<<c.kills<<",\"own\":"<<c.own
             <<",\"attack_corpse\":"<<c.false_attack<<",\"corpse_only\":"<<c.corpse_ticks
             <<",\"attack_live\":"<<c.live_attack<<",\"live_contact\":"<<c.live_ticks
             <<",\"alive_ticks\":"<<c.time_alive<<",\"wall_ticks\":"<<c.wall<<",\"moving_ticks\":"<<c.advancing
             <<",\"mouth_ticks\":"<<c.attached<<",\"exits\":"<<c.exits<<",\"depleted_exits\":"<<c.exit_depleted
             <<",\"path\":"<<c.path<<",\"displacement\":"<<c.displacement<<",\"overflow\":"<<w.clipped
             <<",\"digest\":\""<<std::hex<<w.hash<<std::dec<<"\"}\n";
}
// Machine-check the equivariance of a time history with simultaneous cues,
// and measure independent causal perturbations from the same resting state.
Output challenge(const Animal& a, int port, bool mirror_check=false) {
    AffinityBrainState st{}, reflected{};
    Output out{}, other{};
    for(int t=0;t<16;++t) {
        Input in{}, flip{};
        in[0]=.35f; in[1]=.85f; in[6]=.45f;
        if(port>=0) in[port]=1;
        if(mirror_check) {
            for(int j=0;j<a.net.input_count;++j) in[j]=((t*19+j*37)%101)/100.f;
            for(int j=0;j<a.net.input_count;++j) flip[kInputMirror[j].mate]=in[j]*kInputMirror[j].sign;
            StepAffinityBrain(a.net,reflected,flip,.05f,other,true);
        }
        StepAffinityBrain(a.net,st,in,.05f,out,true);
        if(mirror_check) {
            for(int j=0;j<8;++j) assert(other[j]==out[j]*kOutputMirror[j].sign);
            for(int j=0;j<a.net.hidden_count;++j) assert(st.x[j]==reflected.x[j^1]);
            assert(st.elig==reflected.elig && st.mod==reflected.mod && st.v==reflected.v);
        }
    }
    return out;
}
void characterize(const Cohort& animals, const char* name) {
    int avoid=0, pain=0, trail=0, plume=0, brake=0, switch_count=0;
    for(const auto& a:animals) {
        auto base=challenge(a,-1);
        challenge(a,-1,true);
        // Measurable, signed actuator differences. Fixed cut excludes float dust.
        avoid+=challenge(a,20)[1] < -.05f;
        pain+=.5f*(challenge(a,3)[0]-base[0])>.05f;
        trail+=challenge(a,27)[1]>.05f; plume+=challenge(a,33)[1]>.05f;
        brake+=std::max(0.f,challenge(a,4)[2])-std::max(0.f,base[2])>.05f;
        auto receipt=challenge(a,42);
        switch_count+=receipt[3]>0 && receipt[4]<=0 && (base[3]<=0 || base[4]>0);
    }
    std::cout<<"{\"run\":\""<<name<<"\",\"n\":"<<animals.size()<<",\"avoid_change\":"<<avoid
             <<",\"pain_accel\":"<<pain<<",\"trail_approach\":"<<trail<<",\"plume_approach\":"<<plume
             <<",\"intake_brake\":"<<brake<<",\"receipt_switch\":"<<switch_count<<"}\n";
}
// Compare the same evolved genomes, in the same order, in a separately seeded fresh habitat.
// The ancestor control substitutes each individual's own founder and preserves guild mix.
// Isogenic invasion pairs. Alter one focal founder in the mixed 56-animal
// resident cohort. Disable further mutation to track a known genetic cause.
void invasions(int seed, int workers) {
    const std::array<const char*,8> names{"neutral_herb","neutral_carn","change_away","trail_turn",
                                         "plume_turn","intake_brake","pursuit","strike_receipt"};
    for(int scenario=0;scenario<int(names.size());++scenario) {
        bool carn=scenario==1 || scenario==4 || scenario>=6;
        int focal=carn?0:1;
        World w; initialize(w,seed+300000,1,workers); // every variant shares a zero-ligand mouth port
        auto& gene=w.animals[focal].gene;
        if(scenario==2) gene.in_tx[20*8+5]=-.85f;
        if(scenario==3) gene.in_tx[27*8+6]=.85f;
        if(scenario==4) gene.in_tx[33*8+6]=.85f;
        if(scenario==5) gene.in_tx[4*8]+=.50f;
        if(scenario==6) gene.in_tx[20*8+5]+=.65f;
        if(scenario==7) gene.in_tx[42*8+3]=-1.4f;
        EnforceAffinitySymmetry(gene); compile(w.animals[focal]);
        int peak=1, survive=1, final_n=initial, first_four=0, lost=0, fixed=0;
        for(int gen=1;gen<=10 && survive && !fixed;++gen) {
            season(w,Lesion::intact); reproduce(w,false);
            survive=std::count_if(w.animals.begin(),w.animals.end(),[&](const Animal& a){return a.lineage==focal;});
            final_n=w.animals.size(); peak=std::max(peak,survive);
            if(survive>=4 && !first_four) first_four=gen;
            if(!survive) lost=gen;
            if(survive && survive==final_n) fixed=gen;
        }
        std::cout<<"{\"run\":\"rare_"<<names[scenario]<<"\",\"peak\":"<<peak<<",\"copies\":"<<survive
                 <<",\"population_at_stop\":"<<final_n<<",\"first_four\":"<<first_four
                 <<",\"lost\":"<<lost<<",\"fixed\":"<<fixed<<"}\n";
    }
}
void experiment(int seed,int arm,int workers) {
    use_tail_mutation=(arm&2)!=0; disable_decay=(arm==4);
    if(arm==0 && !abundant) invasions(seed,workers);
    World w; initialize(w,seed,arm,workers);
    Cohort founders=w.animals; characterize(founders,"founder_probes");
    for(int gen=0;gen<generations;++gen) {season(w,Lesion::intact); reproduce(w,true);}
    summarize(w,"evolution",initial); characterize(w.animals,"evolved_probes");
    const std::array<const char*,10> names{"intact","direction","scent","receipt","founder",
                                            "founder_direction","freeze","spin","eta","curl"};
    double edges=0; int scents=0, purchases=0, carn=0, plastic=0, curled=0;
    for(const auto& a:w.animals) {
        edges+=a.net.edges.size(); carn+=a.carn; plastic+=a.net.plastic_channel_mask!=0;
        curled+=std::any_of(a.gene.curl_sym.begin(),a.gene.curl_sym.end(),[](float x){return x!=0;})
                || std::any_of(a.gene.curl_anti.begin(),a.gene.curl_anti.end(),[](float x){return x!=0;});
        bool odor=false,receipt=false;
        for(unsigned j=0;j<a.net.non_input_count();++j)
            for(unsigned k=a.net.row_ptr[j];k<a.net.row_ptr[j+1];++k){
                auto src=a.net.edges[k].src;
                odor|=j==a.net.hidden_count+1 && (src>=27 && src<=38);
                receipt|=a.gene.input_count>42 && src==42;
            }
        scents+=odor; purchases+=receipt;
    }
    std::cout<<"{\"run\":\"genomes\",\"edges_total\":"<<edges<<",\"scent_turn\":"<<scents
             <<",\"receipt_edges_present\":"<<purchases<<",\"carn\":"<<carn<<",\"plastic\":"<<plastic
             <<",\"curl\":"<<curled<<"}\n";
    for(int l=0;l<int(names.size());++l) {
        auto lesion=static_cast<Lesion>(l); Cohort test;
        if(!w.animals.empty()) {
            for(int i=0;i<48;++i) test.push_back(w.animals[(2*i+1)*w.animals.size()/96]);
        }
        for(auto& a:test)
            if(lesion==Lesion::founder || lesion==Lesion::founder_direction) a.gene=founders[a.lineage].gene;
        World garden; initialize(garden,seed+100000,arm,workers,&test);
        for(auto& a:garden.animals) {
            if(lesion==Lesion::eta) a.net.plastic_channel_mask=0;
            if(lesion==Lesion::curl) compile(a,false);
        }
        season(garden,lesion); reproduce(garden,false);
        summarize(garden,names[l],test.size());
        if(l==0 && arm<4 && !abundant) {
            for(auto extra:{Lesion::intact,Lesion::intake}) {
                World visit; initialize(visit,seed+200000,arm,workers,&test);
                visit.record_visits=true;
                // Variable biomass at matched entry points, independent of genotype.
                for(int k=0;k<cells;++k) if(visit.field[k].food) {
                    int shift=50*(k%7);
                    visit.field[k].food-=shift; visit.solar+=shift; visit.soil+=shift;
                }
                season(visit,extra,3600);
                std::cout<<"{\"run\":\""<<(extra==Lesion::intact?"visits60":"visits60_no_intake")
                         <<"\",\"herb_ticks\":"<<visit.herb_time<<",\"herb_food\":"<<visit.herb_food
                         <<",\"visits\":[";
                bool comma=false;
                for(const auto& v:visit.closed) {
                    if(comma) std::cout<<",";
                    std::cout<<"["<<v[0]<<","<<v[1]<<","<<v[2]<<","<<v[3]<<"]"; comma=true;
                }
                std::cout<<"]}\n";
            }
        }
    }
}
}
int main(int argc,char** argv) {
    assert(argc==4); std::cout<<std::setprecision(15);
    int arm=std::stoi(argv[2]); arena::abundant=arm>=8;
    arena::experiment(std::stoi(argv[1]),arm%8,std::stoi(argv[3]));
}
