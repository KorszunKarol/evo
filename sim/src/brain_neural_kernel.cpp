#include "evolution/sim/brain_neural_kernel.h"
#include "evolution/sim/components/brain.h"
#include <algorithm>
#include <array>
#include <array>
#include <cmath>
namespace evolution::sim {
std::pair<double, double> ComputePlasticityAdjust(const evolution::genome::ModulePlasticity* plasticity, const std::array<double, 6>& features) noexcept {
    if (plasticity == nullptr) return {0.0, 1.0};
    double bias_adjust = 0.0;
    if (const auto* bias = plasticity->bias_coeffs()) for (std::size_t i = 0; i < std::min<std::size_t>(bias->size(), features.size()); ++i) bias_adjust += static_cast<double>((*bias)[i]) * features[i];
    double scale_delta = 0.0;
    if (const auto* scale = plasticity->scale_coeffs()) for (std::size_t i = 0; i < std::min<std::size_t>(scale->size(), features.size()); ++i) scale_delta += static_cast<double>((*scale)[i]) * features[i];
    return {bias_adjust, std::clamp(1.0 + scale_delta, 0.1, 3.0)};
}
namespace {
void EvaluateEvoRnn(const evolution::genome::EvoRnn& rnn, std::span<const double> inputs, BrainRuntimeMemoryComponent& runtime, std::span<double> outputs) noexcept {
    const auto* iw=rnn.input_weights(); const auto* rw=rnn.recurrent_weights(); const auto* gi=rnn.gate_input_weights(); const auto* gh=rnn.gate_hidden_weights(); const auto* hb=rnn.hidden_biases(); const auto* gb=rnn.gate_biases(); const auto* ow=rnn.output_weights(); const auto* ob=rnn.output_biases();
    if(!iw||!rw||!gi||!gh||!hb||!gb||!ow||!ob) return;
    const auto hc=std::min<std::size_t>(runtime.hidden.size(),std::max<std::uint32_t>(1U,rnn.hidden_count())); const auto ic=std::min<std::size_t>(inputs.size(),rnn.input_count()); const auto oc=std::min<std::size_t>(outputs.size(),rnn.output_count()); if(!hc||!oc)return;
    const auto previous=runtime.hidden;
    for(std::size_t h=0;h<hc;++h){ double c=h<hb->size()?hb->Get(h):0.,g=h<gb->size()?gb->Get(h):-1.; const auto ir=h*static_cast<std::size_t>(rnn.input_count()); for(std::size_t i=0;i<ic;++i){if(ir+i<iw->size())c+=iw->Get(ir+i)*inputs[i];if(ir+i<gi->size())g+=gi->Get(ir+i)*inputs[i];} const auto hr=h*static_cast<std::size_t>(rnn.hidden_count()); for(std::size_t j=0;j<hc;++j){if(hr+j<rw->size())c+=rw->Get(hr+j)*previous[j];if(hr+j<gh->size())g+=gh->Get(hr+j)*previous[j];} const double u=1./(1.+std::exp(-g)); runtime.hidden[h]=std::clamp((1.-u)*previous[h]+u*std::tanh(c),-1.,1.);}
    const auto stride=static_cast<std::size_t>(rnn.input_count()+rnn.hidden_count()); for(std::size_t o=0;o<oc;++o){double v=o<ob->size()?ob->Get(o):0.; const auto row=o*stride; for(std::size_t i=0;i<ic;++i)if(row+i<ow->size())v+=ow->Get(row+i)*inputs[i]; const auto ho=row+static_cast<std::size_t>(rnn.input_count()); for(std::size_t h=0;h<hc;++h)if(ho+h<ow->size())v+=ow->Get(ho+h)*runtime.hidden[h]; outputs[o]=std::tanh(v);}
}
}
void EvaluatePreparedNeuralModules(std::span<const PreparedNeuralModule> modules,std::span<const double> inputs,std::span<double> outputs,BrainRuntimeMemoryComponent* recurrent,bool blend,std::vector<double>& buffer,std::vector<double>& weights){std::fill(outputs.begin(),outputs.end(),0.);weights.assign(outputs.size(),0.);for(const auto&m:modules){std::span<double>d=outputs;if(blend){buffer.assign(m.output_count,0.);d=buffer;}if(m.mlp)genetics::BrainMlp::Evaluate(*m.mlp,inputs,d);else if(m.neat)m.neat->evaluate(inputs,d);else if(m.rnn&&recurrent)EvaluateEvoRnn(*m.rnn,inputs,*recurrent,d);if(blend){for(std::size_t o=0;o<std::min(outputs.size(),d.size());++o){outputs[o]+=m.gate*(d[o]+m.plasticity.first)*m.plasticity.second;weights[o]+=m.gate;}}}if(blend)for(std::size_t o=0;o<outputs.size();++o)outputs[o]/=std::max(1.,weights[o]);}
}
