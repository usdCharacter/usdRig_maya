// Maya's two-by-two global FFD samples the live input in base-lattice space.
#include "rigExec/api/opPorts.h"
#include "rigExec/api/registry.h"
#include "rigExecScene/externalOps.h"
#include "rigExecStdTypes/stdTypes.h"
#include <cmath>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
namespace {
using namespace rigExec;
using rigExecStd::Mat4d;
using rigExecStd::Vec3d;
using rigExecStd::Vec3f;
using Points=rigExecStd::RigExecArray<Vec3f>;
using Floats=rigExecStd::RigExecArray<float>;
RIGEXEC_DEFINE_OP_HANDLE(MayaFfd)
RIGEXEC_DEFINE_PORT_HANDLE(MayaFfdPoints)
RIGEXEC_DEFINE_PORT_HANDLE(MayaFfdCage)
RIGEXEC_DEFINE_PORT_HANDLE(MayaFfdOutside)
RIGEXEC_DEFINE_PORT_HANDLE(MayaFfdWeights)
RIGEXEC_DEFINE_PORT_HANDLE(MayaFfdBase)
RIGEXEC_DEFINE_PORT_HANDLE(MayaFfdOut)
bool Fail(std::string *error,const char *why) {if(error)*error=std::string("MayaFfd: ")+why;return false;}
template<class V> bool Finite(const V &v) {return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);}
struct State { std::vector<Vec3f> points; };
// What the counts and host values show, before a frame runs; Run keeps the
// checks for what only the frame shows (a fed count, a changed lookup).
bool Validate(const RigExecOpCheck &check,std::string *error) {
    const auto count=[&](const RigExecPortHandle &port) {return check.elements?check.elements[port.Index()]:SIZE_MAX;};
    const size_t cage=count(MayaFfdCage()),weights=count(MayaFfdWeights()),points=count(MayaFfdPoints());
    if(cage!=SIZE_MAX && cage!=8)return Fail(error,"the cage needs eight points");
    const auto *outside=static_cast<const int32_t *>(check.batch.inputs[check.k*check.batch.portCount+MayaFfdOutside().Index()]);
    if(outside && (*outside<0 || *outside>1))return Fail(error,"unsupported outside-lattice mode");
    if(weights!=SIZE_MAX && weights!=kRigExecPortUnfed && points!=SIZE_MAX && weights!=0 && weights!=points)return Fail(error,"one weight per point is needed");
    return true;
}
RigExecRangePlan Plan(const RigExecOpBatch &,size_t) {return RigExecRangePlan::Whole;}
bool Run(const RigExecOpBatch &batch,size_t k,const RigExecOpRange &range,std::string *error) {
    using opPorts::In;
    const RigExecOpIo io=RigExecBatchInstance(batch,k);
    auto &points=static_cast<State *>(RigExecBatchState(batch,k))->points;points.resize(range.count);
    const auto &groups=*static_cast<const RigExecOpGroups *>(range.at[MayaFfdPoints().Index()]);
    for(size_t h=0;h<groups.groups;++h) {
        const auto *from=static_cast<const Vec3f *>(groups.points[h]);
        for(int i=groups.bounds[h];i<groups.bounds[h+1];++i)points[size_t(i)]=from[i-groups.bounds[h]];
    }
    const auto &cage=*In<Points>(io,MayaFfdCage());const auto &weights=*In<Floats>(io,MayaFfdWeights());const int outside=*In<int32_t>(io,MayaFfdOutside());
    if(cage.Size()!=8)return Fail(error,"the cage needs eight points");
    if(outside<0 || outside>1)return Fail(error,"unsupported outside-lattice mode");
    if(weights.Size()!=0 && weights.Size()!=range.count)return Fail(error,"one weight per point is needed");
    for(size_t c=0;c<8;++c)if(!Finite(cage[c]))return Fail(error,"a cage point is not finite");
    const auto &base=*In<Mat4d>(io,MayaFfdBase());
    if(!(std::abs(base.GetDeterminant())>=1e-12))return Fail(error,"the base lattice is singular");
    const Mat4d inverse=base.GetInverse();
    auto *out=static_cast<Vec3f *>(range.at[MayaFfdOut().Index()]);
    for(size_t j=range.begin;j<range.end;++j) {
        const Vec3d point(points[j][0],points[j][1],points[j][2]),uvw=inverse.Transform(point)+Vec3d(.5,.5,.5);
        if(!Finite(uvw))return Fail(error,"a point is not finite");
        auto &result=out[j-range.begin];result=points[j];
        if(outside==0 && (uvw[0]<0 || uvw[0]>1 || uvw[1]<0 || uvw[1]>1 || uvw[2]<0 || uvw[2]>1))continue;
        Vec3d placed(0,0,0);
        for(int z=0;z<2;++z)for(int y=0;y<2;++y)for(int x=0;x<2;++x) {
            const auto &corner=cage[size_t((z*2+y)*2+x)];
            placed+=Vec3d(corner[0],corner[1],corner[2])*(x?uvw[0]:1-uvw[0])*(y?uvw[1]:1-uvw[1])*(z?uvw[2]:1-uvw[2]);
        }
        const Vec3d offset=placed-point;const float weight=weights.Size()==0?1:weights[j];
        result+=Vec3f(float(offset[0]),float(offset[1]),float(offset[2]))*weight;
        if(!Finite(result))return Fail(error,"a deformed point is not finite");
    }
    return true;
}
constexpr uint32_t kIn=kRigExecPortInput;
const RigExecPortDesc kPorts[]={
    {&MayaFfdPoints(),&rigExecStd::Vec3fArray(),kIn|kRigExecPortNeighbourhood,"points"},
    {&MayaFfdCage(),&rigExecStd::Vec3fArray(),kIn,"cage"},
    {&MayaFfdOutside(),&rigExecStd::IntType(),kIn,"outside"},
    {&MayaFfdWeights(),&rigExecStd::FloatArray(),kIn,"weights"},
    {&MayaFfdBase(),&rigExecStd::Mat4dType(),kIn,"base"},
    {&MayaFfdOut(),&rigExecStd::Vec3fArray(),kRigExecPortOutput|kRigExecPortPointwise,"out",RigExecOutputBound::Input,&MayaFfdPoints()},
};
const RigExecOpDesc kDesc=[] {
    RigExecOpDesc d;d.nameSpace="maya";d.name="MayaFfd";d.ports=kPorts;d.portCount=std::size(kPorts);
    d.validate=&Validate;d.capabilities=kRigExecOpRanged;d.range.plan=&Plan;d.range.run=&Run;
    d.state.size=sizeof(State);d.state.align=alignof(State);
    d.state.create=[](void *to) {std::uninitialized_value_construct_n(static_cast<State *>(to),1);};
    d.state.copy=[](void *to,const void *from) {std::uninitialized_copy_n(static_cast<const State *>(from),1,static_cast<State *>(to));};
    d.state.reset=[](void *to) {*static_cast<State *>(to)=State();};
    d.state.destroy=[](void *to) {std::destroy_at(static_cast<State *>(to));};
    return d;
}();
const RigExecOpLibraryDesc kLibrary=[] {
    RigExecOpLibraryDesc d;d.name="usdMayaRigOps";
    d.registerOps=[](RigExecOpRegistrar &registrar) {registrar.Add(MayaFfd(),kDesc);};return d;
}();
bool Build(const RigExecExternalOpContext &,RigExecRigDescBuilder &builder,RigExecExternalOpPlan &plan,std::string *) {
    using Source=RigExecExternalOpSource;
    plan.node=builder.AddOp(MayaFfd());plan.out=&MayaFfdOut();
    plan.feeds={{&MayaFfdPoints(),Source::Points,0},{&MayaFfdCage(),Source::Input,0},{&MayaFfdOutside(),Source::Input,1},
        {&MayaFfdWeights(),Source::Input,2},{&MayaFfdBase(),Source::Transform,0}};
    return true;
}
const RigExecExternalOpBinder kBinders[]={{sizeof(RigExecExternalOpBinder),"RigExecMayaFfd",&MayaFfd,&Build}};
const RigExecExternalOpBinderTable kBinderTable={kRigExecExternalOpBinderAbiVersion,kBinders,std::size(kBinders)};
}
RIGEXEC_OP_LIBRARY_ENTRY(usdMayaRigOps) {return &kLibrary;}
RIGEXEC_EXTERNAL_OP_BINDERS_ENTRY(usdMayaRigOps) {return &kBinderTable;}
