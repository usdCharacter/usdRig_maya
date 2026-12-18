// Binds RigExecMayaFfd: its cage and base lattice are read at the phase their
// relationships declare (rigExecReadPhase); the importer declares final.
#include "rigExec/api/moverRegistry.h"
#include "rigExecScene/sceneDescriptors.h"
#include "usdMayaRigOpsSchema.h"
#include "pxr/usd/usdGeom/pointBased.h"
PXR_NAMESPACE_USING_DIRECTIVE
using namespace rigExec;
namespace {
const TfToken kCage("rigExec:cage"),kTransform("rigExec:transform"),kOutside("inputs:outside"),kWeights("inputs:pointWeights"),kPoints("points");
// The order the op's binder indexes: cage, outside mode, point weights.
std::vector<RigExecRevisionLeafKey> Inputs(const SdfPath &mover,const SdfPath &cage) {
    auto key=[](const SdfPath &path,RigExecRevisionLeafType type,VtValue fallback) {
        return RigExecRevisionLeafKey{path,type,RigExecRevisionLeafTime::AtTime,RigExecRevisionLeafFlavour::Resolved,std::move(fallback)};
    };
    return {key(cage,RigExecRevisionLeafType::Vec3fArray,VtValue(VtVec3fArray())),
        key(mover.AppendProperty(kOutside),RigExecRevisionLeafType::Int,VtValue(int(usdMayaRigOpsSchema::inputs_outside))),
        key(mover.AppendProperty(kWeights),RigExecRevisionLeafType::FloatArray,VtValue(VtFloatArray()))};
}
void Fill(const SdfPathVector &cage,const SdfPathVector &base,const RigExecReadPhase &cagePhase,const RigExecReadPhase &basePhase,RigExecRevisionBinding *binding) {
    if(cage.size()==1) {
        binding->cagePoints=cage[0].IsPrimPath()?cage[0].AppendProperty(kPoints):cage[0];
        if(!cagePhase.IsBase())binding->phases[binding->cagePoints]=cagePhase;
    }
    if(base.size()==1)binding->transform=base[0];
    binding->transformPhase=basePhase;
}
// A captured relationship's phase: base or final, the two a lattice reads.
bool PhaseOf(const TfToken &authored,RigExecReadPhase *phase,std::string *error) {
    if(authored==RigExecSceneBasePhase) {*phase={};return true;}
    if(authored==RigExecSceneFinalPhase) {*phase={RigExecReadPhaseKind::Final,{}};return true;}
    if(error)*error="Maya FFD reads its cage and base lattice at the base or final phase";
    return false;
}
void Bind(const RigExecMoverBindContext &ctx) {
    Fill(RigExecRelationshipTargets(ctx.moverPrim,kCage),RigExecRelationshipTargets(ctx.moverPrim,kTransform),
        RigExecPhaseForInput(ctx.moverPrim,kCage),RigExecPhaseForInput(ctx.moverPrim,kTransform),ctx.binding);
}
bool Validate(const RigExecMoverValidateContext &ctx,std::string *error) {
    const auto cage=RigExecRelationshipTargets(ctx.prim,kCage),base=RigExecRelationshipTargets(ctx.prim,kTransform);
    const auto points=cage.size()==1?UsdGeomPointBased(ctx.stage->GetPrimAtPath(cage[0].GetPrimPath())):UsdGeomPointBased();
    if(!points || base.size()!=1 || !ctx.stage->GetPrimAtPath(base[0])) {*error="Maya FFD requires one point cage and one base matrix provider";return false;}
    VtVec3fArray corners;points.GetPointsAttr().Get(&corners);
    if(corners.size()!=8) {*error="Maya FFD supports only a two-by-two-by-two cage";return false;}
    return true;
}
void DeclareInputs(const RigExecMoverBindContext &ctx,std::vector<RigExecRevisionLeafKey> *inputs) {
    *inputs=Inputs(ctx.moverPrim.GetPath(),ctx.binding->cagePoints);
}
bool CompileScene(const RigExecSceneDescriptors &scene,const SdfPath &mover,const SdfPath &,RigExecRevisionBinding *binding,std::string *error) {
    if(!binding)return false;
    const auto cage=scene.relationships.find(mover.AppendProperty(kCage)),base=scene.relationships.find(mover.AppendProperty(kTransform));
    if(cage==scene.relationships.end() || base==scene.relationships.end() || cage->second.fact.targets.size()!=1 || base->second.fact.targets.size()!=1) {
        if(error)*error="Maya FFD requires one point cage and one base matrix provider";
        return false;
    }
    RigExecReadPhase cagePhase,basePhase;
    if(!PhaseOf(cage->second.readPhase,&cagePhase,error) || !PhaseOf(base->second.readPhase,&basePhase,error))return false;
    Fill({cage->second.fact.targets.front()},{base->second.fact.targets.front()},cagePhase,basePhase,binding);
    binding->externalInputs=Inputs(mover,binding->cagePoints);return true;
}
}
namespace rigExec {
RigExecMoverHandler MakeMayaFfdAdapter(std::string_view schemaType) {
    RigExecMoverHandler h(schemaType,&RigExecFixedMoverOp<RigExecRevisionOp::External>,RigExecMoverDomain::Points);
    h.singleTarget=true;h.bind=&Bind;h.validate=&Validate;
    h.frameRelationships={"rigExec:transform"};h.transformRelationship="rigExec:transform";
    h.declareExternalInputs=&DeclareInputs;h.compileScene=&CompileScene;h.hasScalarOracle=false;return h;
}
}
