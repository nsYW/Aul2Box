#include "dsp_dynamics.hpp"
#include "audio_simd.hpp"
#include "dsp_pitch_vocal.hpp"
using namespace saudio;
int main(){
 constexpr int sr=48000;
 int failures=0;
 for(double la: {0.,3.,10.}) {
   for (double amp : {1.0,1.35,2.0}) {
    DynamicsState d;d.reset(sr);
    DynamicsParams p;p.lookahead_ms=la;p.ceiling_db=-0.3;
    std::vector<float> a(sr+22), q(sr+11);
    for(int i=0;i<sr;++i)a[11+i]=(float)(amp*sin(kTwoPi*i*12000/sr+kPi/4));
    d.process_block(a.data()+11,nullptr,sr,sr,p);
    const auto&t=get_bs1770_true_peak_table();
    simd_true_peak_4x_fir12_block(a.data(),sr+11,t.phase1,t.phase2,t.phase3,q.data());
    const double peak=lin_to_db(*std::max_element(q.begin(),q.begin()+sr));
    if (peak > -0.299 || std::abs(peak-d.last_telemetry().true_peak_dbtp)>1e-4) ++failures;
    printf("amp %.2f la %.0f telemetry %.5f output4x_noTail %.5f steady4x %.5f\n",amp,la,d.last_telemetry().true_peak_dbtp,lin_to_db(*std::max_element(q.begin(),q.end()-100)),lin_to_db(*std::max_element(q.begin()+5000,q.end()-100)));
   }
 }
 for(double scale:{1.,0.01}){
   DynamicsState d; d.reset(sr); DynamicsParams p;p.limiter_enable=false;
   std::vector<float> a(sr*10);
   for(int i=0;i<(int)a.size();++i)a[i]=(float)(0.1*(i<2*sr?1.:scale)*sin(kTwoPi*i*1000/sr));
   for(int i=0;i<(int)a.size();i+=480)d.process_block(a.data()+i,nullptr,480,sr,p);
   if(std::abs(d.last_integrated_lufs()-measure_lufs_mono(a.data(),a.size(),sr))>1e-4) ++failures;
   printf("quiet ratio %.2f online %.6f offline %.6f\n",scale,d.last_integrated_lufs(),measure_lufs_mono(a.data(),a.size(),sr));
 }
 std::vector<float> reference;
 for(int n:{128,480,1600,4800,127}){
   PitchVocalState ps; ps.reset(sr); PitchVocalParams p;p.semitones=12;
   std::vector<float> a(sr*2);
   for(int i=0;i<(int)a.size();++i)a[i]=(float)(0.1*sin(kTwoPi*i*440/sr+0.2));
   for(int i=0;i<(int)a.size();i+=n)ps.process_block(a.data()+i,nullptr,std::min(n,int(a.size())-i),sr,p);
   if (reference.empty()) reference=a;
   if (a!=reference || std::count(a.begin()+ps.latency_samples()+1,a.end(),0.0f)>10) ++failures;
   printf("block %d WSOLA first %d zeros first 6000: %d\n",n,(int)(std::find_if(a.begin(),a.end(),[](float x){return fabsf(x)>1e-6;})-a.begin()),(int)std::count(a.begin(),a.begin()+6000,0.0f));
 }
 return failures;
}
