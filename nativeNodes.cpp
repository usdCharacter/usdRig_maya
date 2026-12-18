#include "nativeNodes.h"
#include "rigExecAuthoring/schemaAuthoring.h"
#include "pxr/base/gf/rotation.h"
#include "pxr/base/gf/vec2f.h"
#include "pxr/base/gf/vec4d.h"
#include "pxr/usd/usdGeom/imageable.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>
namespace usdMayaRig {
namespace {
GfMatrix4d Translation(const GfVec3d &v) {GfMatrix4d m(1);m.SetTranslate(v);return m;}
GfMatrix4d Scaling(const GfVec3d &v) {GfMatrix4d m(1);m.SetScale(v);return m;}
bool Constant(const NativeNumber &n) {return n.path.IsEmpty();}
NativeNumber Fixed(double value) {return NativeNumber{{},value};}
NativeNumber Invalid() {NativeNumber n;n.valid=false;return n;}
void Append(SdfPathVector *to,const SdfPathVector &from) {
    for(const auto &path:from)if(std::find(to->begin(),to->end(),path)==to->end())to->push_back(path);
}
NativeNumber Shifted(NativeNumber n,double factor,double offset) {
    if(factor==0)return Fixed(offset);
    n.value=n.value*factor+offset;if(!Constant(n))n.factor*=factor;return n;
}
std::string Key(const NativeNumber &n) {
    std::ostringstream s;s.precision(17);s<<n.path<<'|'<<n.factor<<'|'<<n.value<<'|';return s.str();
}
double Evaluate(NativeOp op,double a,double b,double c) {
    const float x=float(a),y=float(b);
    switch(op) {
    case NativeOp::MultiplyAdd:return a*b+c;
    case NativeOp::Lerp:return a*c+b*(1-c);
    case NativeOp::Divide:return b==0?0:a/b;
    case NativeOp::Power:return std::pow(a,b);
    case NativeOp::FloatAdd:return x+y;
    case NativeOp::FloatSubtract:return x-y;
    case NativeOp::FloatMultiply:return x*y;
    case NativeOp::FloatDivide:return b==0?0:x/y;
    case NativeOp::Clamp01:return std::clamp(a,0.0,1.0);
    case NativeOp::Smooth:return a*a*(3-2*a);
    case NativeOp::AtLeast:return a>=b?1:0;
    case NativeOp::Equal:return x==y?1:0;
    case NativeOp::NotEqual:return x!=y?1:0;
    case NativeOp::Greater:return x>y?1:0;
    case NativeOp::GreaterEqual:return x>=y?1:0;
    case NativeOp::Less:return x<y?1:0;
    case NativeOp::LessEqual:return x<=y?1:0;
    case NativeOp::Float:return x;
    }
    throw std::runtime_error("invalid Maya scalar operation");
}
}
NativeFactor Times(const GfMatrix4d &m) {NativeFactor f{NativeFactor::Matrix};f.matrix.value=m;return f;}
NativeFactor Times(const NativeMatrix &m) {NativeFactor f{NativeFactor::Matrix};f.matrix=m;return f;}
NativeFactor FrameOf(const SdfPath &p) {NativeFactor f{NativeFactor::Frame};f.frame=p;return f;}
NativeFactor InverseFrameOf(const SdfPath &p) {NativeFactor f{NativeFactor::InverseFrame};f.frame=p;return f;}

UsdPrim NativeNodes::Define(const char *type,const char *name) {
    return stage->DefinePrim(SdfPath("/Rig/Mechanisms").AppendChild(TfToken(std::string(name)+"_"+std::to_string(serial++))),TfToken(type));
}
NativeMatrix NativeNodes::Output(UsdPrim node,SdfPathVector providers) {
    node.CreateRelationship(TfToken("rigExec:poseInputs")).SetTargets(providers);
    return {node.CreateAttribute(TfToken("outputs:matrix"),SdfValueTypeNames->Matrix4d).GetPath(),GfMatrix4d(1),std::move(providers)};
}
void NativeNodes::Connect(UsdAttribute attribute,const SdfPath &source,bool number) {
    attribute.SetConnections({source});
    // Number properties are written by movers; their readers want the result.
    if(number)attribute.SetMetadata(TfToken("rigExecReadPhase"),VtValue(std::string("final")));
}
void NativeNodes::Set(UsdPrim node,const char *name,const NativeMatrix &m,SdfPathVector *providers) {
    auto attribute=node.CreateAttribute(TfToken(name),SdfValueTypeNames->Matrix4d);
    if(m.path.IsEmpty())attribute.Set(m.value);else {Connect(attribute,m.path,false);Append(providers,m.providers);}
}
void NativeNodes::Channels(UsdPrim node,char channel,const std::array<NativeNumber,3> &values,SdfPathVector *providers) {
    for(int axis=0;axis<3;++axis) {
        auto attribute=node.CreateAttribute(TfToken(std::string("inputs:")+channel+"xyz"[axis]),SdfValueTypeNames->Double);
        if(Constant(values[axis]))attribute.Set(values[axis].value);else {Connect(attribute,values[axis].path,true);Append(providers,values[axis].providers);}
    }
}
NativeMatrix NativeNodes::Product(const std::vector<NativeFactor> &input) {
    std::vector<NativeFactor> factors;
    auto append=[&](const NativeFactor &f) {
        if(f.kind==NativeFactor::Matrix && f.matrix.path.IsEmpty()) {
            if(f.matrix.value==GfMatrix4d(1))return;
            if(!factors.empty() && factors.back().kind==NativeFactor::Matrix && factors.back().matrix.path.IsEmpty()) {factors.back().matrix.value*=f.matrix.value;return;}
        }
        factors.push_back(f);
    };
    for(auto f:input) {
        if(f.kind==NativeFactor::Frame || f.kind==NativeFactor::InverseFrame) {if(!f.frame.IsEmpty())append(f);continue;}
        if(f.kind==NativeFactor::Matrix) {append(f);continue;}
        const bool scale=f.kind==NativeFactor::Scale;
        if(scale || f.kind==NativeFactor::Translate) {
            for(int axis=0;axis<3;++axis)if(f.channels[axis].framed) {
                std::array<NativeNumber,3> one{Fixed(1),Fixed(1),Fixed(1)};one[axis]=f.channels[axis];
                append(Times(scale?ScaleMatrix(one):Along(f.channels[axis],axis)));f.channels[axis]=Fixed(scale?1:0);
            }
            auto &c=f.channels;GfVec3d fixed(scale?1:0);bool live=false;
            for(int axis=0;axis<3;++axis) {
                // Constant parts need no number mover.
                if(Constant(c[axis])) {fixed[axis]=c[axis].value;c[axis]=Fixed(scale?1:0);continue;}
                live=true;
                if(scale && c[axis].value!=0)c[axis]=Property(c[axis]);
                if(scale) {fixed[axis]=c[axis].factor;c[axis].factor=1;}
                else {fixed[axis]=c[axis].value;c[axis].value=0;c[axis]=Property(c[axis]);}
            }
            append(Times(scale?Scaling(fixed):Translation(fixed)));if(live)append(f);
        } else {
            if(f.channels[0].framed)throw std::runtime_error("a rotation channel cannot read a number measured on frames");
            GfVec3d axis(0);axis[f.kind-NativeFactor::RotateX]=1;
            auto &c=f.channels[0];append(Times(GfMatrix4d(GfRotation(axis,c.value),GfVec3d(0))));
            if(!Constant(c)) {c.value=0;c=Property(c);append(f);}
        }
    }
    if(factors.empty())return {};
    if(factors.size()==1 && factors[0].kind==NativeFactor::Matrix)return factors[0].matrix;
    // inverse(sourceObject) * inverseBind * source is the engine's skin influence.
    {
        size_t k=factors[0].kind==NativeFactor::InverseFrame?1:0;const size_t object=k;
        if(k<factors.size() && factors[k].kind==NativeFactor::Matrix)++k;
        if(k+1==factors.size() && factors[k].kind==NativeFactor::Frame) {
            auto node=Define("RigExecSkinInfluence","influence");SdfPathVector providers;
            node.CreateAttribute(TfToken("inputs:fromBind"),SdfValueTypeNames->Bool,SdfVariabilityUniform).Set(false);
            if(object) {node.CreateRelationship(TfToken("rigExec:sourceObject")).SetTargets({factors[0].frame});Append(&providers,{factors[0].frame});}
            if(k>object)Set(node,"inputs:inverseBind",factors[object].matrix,&providers);
            node.CreateRelationship(TfToken("rigExec:source")).SetTargets({factors[k].frame});Append(&providers,{factors[k].frame});
            return Output(node,providers);
        }
    }
    // RigExecArmatureParent multiplies, in this order: scale, rotate X, Y, Z,
    // translate, local, parent, inverse(sourceObject), inverseBind, source.
    auto slot=[](const NativeFactor &f,int from) {
        auto first=[&](std::initializer_list<int> slots) {for(int s:slots)if(s>=from)return s;return -1;};
        switch(f.kind) {
        case NativeFactor::Scale:return first({0});
        case NativeFactor::RotateX:return first({1});
        case NativeFactor::RotateY:return first({2});
        case NativeFactor::RotateZ:return first({3});
        case NativeFactor::Translate:return first({4});
        case NativeFactor::Matrix:return first({5,8});
        case NativeFactor::Frame:return first({6,9});
        case NativeFactor::InverseFrame:return first({7});
        }
        return -1;
    };
    std::vector<int> slots;int from=0;
    for(const auto &f:factors) {const int s=slot(f,from);if(s<0)break;slots.push_back(s);from=s+1;}
    NativeMatrix rest;
    if(slots.size()<factors.size()) {
        while(slots.back()>7)slots.pop_back();
        rest=Product({factors.begin()+slots.size(),factors.end()});
    }
    auto node=Define("RigExecArmatureParent","product");SdfPathVector providers;
    for(size_t i=0;i<slots.size();++i) {
        const auto &f=factors[i];
        switch(slots[i]) {
        case 0:Channels(node,'s',f.channels,&providers);break;
        case 1:case 2:case 3: {
            auto attribute=node.CreateAttribute(TfToken(std::string("inputs:r")+"xyz"[slots[i]-1]),SdfValueTypeNames->Double);
            Connect(attribute,f.channels[0].path,true);Append(&providers,f.channels[0].providers);break;
        }
        case 4:Channels(node,'t',f.channels,&providers);break;
        case 5:Set(node,"inputs:local",f.matrix,&providers);break;
        case 8:Set(node,"inputs:inverseBind",f.matrix,&providers);break;
        default:
            node.CreateRelationship(TfToken(slots[i]==6?"rigExec:parent":slots[i]==7?"rigExec:sourceObject":"rigExec:source")).SetTargets({f.frame});Append(&providers,{f.frame});
        }
    }
    if(slots.size()<factors.size())Set(node,"inputs:inverseBind",rest,&providers);
    return Output(node,providers);
}
NativeMatrix NativeNodes::Position(const NativeMatrix &m) {
    if(m.path.IsEmpty())return {{},Translation(m.value.ExtractTranslation()),{}};
    auto node=Define("RigExecCopyFrame","position");SdfPathVector providers;
    node.CreateAttribute(TfToken("inputs:preserveLocation"),SdfValueTypeNames->Bool,SdfVariabilityUniform).Set(true);
    Set(node,"inputs:incoming",m,&providers);return Output(node,providers);
}
NativeMatrix NativeNodes::Inverse(const NativeMatrix &m) {
    if(m.path.IsEmpty())return {{},m.value.GetInverse(),{}};
    auto node=Define("RigExecMappedFrame","inverse");SdfPathVector providers;
    Set(node,"inputs:sourceRest",m,&providers);return Output(node,providers);
}
SdfPath NativeNodes::Identity() {if(identity.IsEmpty())identity=Provider({});return identity;}
void NativeNodes::Drive(UsdPrim provider,const NativeMatrix &m) {
    const auto driven=m.path.IsEmpty()?Product({Times(m),FrameOf(Identity())}):m;
    Connect(provider.GetAttribute(TfToken("posed:space")),driven.path,false);
}
SdfPath NativeNodes::Provider(const NativeMatrix &m) {
    const auto key=m.path.GetString();
    if(!m.path.IsEmpty() && frames.count(key))return frames.at(key);
    const auto path=SdfPath("/Rig/BindFrames").AppendChild(TfToken("frame_"+std::to_string(serial++)));
    auto provider=rigExec::RigExecSchemaPrim::Define(stage,path,TfToken("RigExecJoint"));
    provider.SetAttribute(TfToken("rest:space"),VtValue(m.value));provider.SetAttribute(TfToken("guide:radius"),VtValue(0.0));
    if(!m.path.IsEmpty()) {Drive(provider.GetPrim(),m);frames[key]=path;}return path;
}
NativeMatrix NativeNodes::Sum(const SdfPathVector &targets,const VtMatrix4dArray &binds,VtDoubleArray weights) {
    if(weights.empty())weights.assign(targets.size(),1);
    double total=0;for(double weight:weights)total+=weight;
    // The blend divides by the weights' sum; undo it in the bind matrices.
    auto scaled=binds;for(auto &bind:scaled)bind*=total;
    auto node=Define("RigExecConstraintFrame","sum");SdfPathVector providers{Identity()};Append(&providers,targets);
    node.CreateAttribute(TfToken("inputs:operation"),SdfValueTypeNames->Token,SdfVariabilityUniform).Set(TfToken("ARMATURE_BLEND"));
    VtIntArray indices(targets.size());for(size_t i=0;i<targets.size();++i)indices[i]=int(i);
    node.CreateAttribute(TfToken("inputs:targetIndices"),SdfValueTypeNames->IntArray).Set(indices);
    node.CreateAttribute(TfToken("inputs:objectIndices"),SdfValueTypeNames->IntArray).Set(VtIntArray(targets.size(),0));
    node.CreateAttribute(TfToken("inputs:targetBinds"),SdfValueTypeNames->Matrix4dArray).Set(scaled);
    node.CreateAttribute(TfToken("inputs:targetWeights"),SdfValueTypeNames->DoubleArray).Set(weights);
    node.CreateRelationship(TfToken("rigExec:targets")).SetTargets(targets);
    node.CreateRelationship(TfToken("rigExec:targetObjects")).SetTargets({Identity()});
    return Output(node,providers);
}
NativeMatrix NativeNodes::ScaleMatrix(const std::array<NativeNumber,3> &scale) {
    for(int axis=0;axis<3;++axis)if(scale[axis].framed) {
        // Constant row and column selections move the number from the last row
        // of its translation matrix onto the diagonal. The preserved identity
        // origin then restores the last row they leave empty.
        GfMatrix4d left(0.0),right(0.0);const int o1=(axis+1)%3,o2=(axis+2)%3;
        left[axis][3]=left[o1][1]=left[o2][2]=1;right[0][axis]=right[1][o1]=right[2][o2]=1;
        auto product=Product({Times(left),Times(Along(scale[axis],0)),Times(right)});
        auto node=Define("RigExecConstraintFrame","scale");SdfPathVector providers;
        node.CreateAttribute(TfToken("inputs:operation"),SdfValueTypeNames->Token,SdfVariabilityUniform).Set(TfToken("PRESERVE_ORIGIN"));
        Set(node,"inputs:incoming",product,&providers);const auto framed=Output(node,providers);
        auto others=scale;others[axis]=Fixed(1);return Product({Times(framed),Times(ScaleMatrix(others))});
    }
    NativeFactor f{NativeFactor::Scale};f.channels=scale;return Product({f});
}
NativeMatrix NativeNodes::NonzeroScale(const std::array<NativeNumber,3> &scale) {
    std::string key;bool constant=true;
    for(const auto &s:scale) {key+=Key(s);constant=constant && Constant(s);}
    if(constant) {GfVec3d v;for(int i=0;i<3;++i)v[i]=scale[i].value==0?1e-12:scale[i].value;return {{},Scaling(v),{}};}
    if(scales.count(key))return scales.at(key);
    const auto result=Sum({Provider(ScaleMatrix(scale)),Identity()},{GfMatrix4d(1),GfMatrix4d(GfVec4d(1,1,1,0))},{1,1e-12});
    scales[key]=result;return result;
}
NativeMatrix NativeNodes::OrthonormalFrame(const NativeMatrix &m,int normal,int tangent) {
    if(normal<0 || normal>2 || tangent<0 || tangent>2 || normal==tangent)throw std::runtime_error("invalid pin axes");
    auto constraint=[&](const char *operation,const NativeMatrix &incoming,const SdfPath &source) {
        auto node=Define("RigExecConstraintFrame","orient");SdfPathVector providers;
        node.CreateAttribute(TfToken("inputs:operation"),SdfValueTypeNames->Token,SdfVariabilityUniform).Set(TfToken(operation));
        Set(node,"inputs:incoming",incoming,&providers);
        if(!source.IsEmpty()) {node.CreateRelationship(TfToken("rigExec:source")).SetTargets({source});Append(&providers,{source});}
        return Output(node,providers);
    };
    // Stretching the rows (-second, tangent, tangent) from the origin towards
    // the tangent leaves (tangent x normal, tangent, normal), not yet unit.
    GfMatrix4d end(0.0),rows(0.0);end[3][0]=1;rows[0][1]=-1;rows[1][0]=rows[2][0]=1;
    const auto target=Provider(Position(Product({Times(end),Times(m)})));
    const auto incoming=constraint("PRESERVE_ORIGIN",Product({Times(rows),Times(m)}),{});
    const auto stretched=Provider(constraint("STRETCH_TO",incoming,target));
    const auto unit=constraint("COPY_ROTATION",Position(m),stretched);
    GfMatrix4d axes(0.0);axes[normal][2]=axes[tangent][1]=axes[3][3]=1;axes[3-normal-tangent][0]=(normal+1)%3==tangent?-1:1;
    return Product({Times(axes),Times(unit)});
}
NativeMatrix NativeNodes::SkinnedRows(const std::vector<GfVec3d> &points,const SdfPathVector &influences,const std::vector<int> &indices,
        const std::vector<float> &weights,int slots,const std::array<std::vector<double>,3> &rows,const GfMatrix4d &first) {
    if(slots<1 || indices.size()!=weights.size() || (!indices.empty() && indices.size()!=points.size()*slots))throw std::runtime_error("invalid attachment skin layout");
    // Only the influences that weigh in are read, so that moving one does not
    // recompute unrelated attachments. -1 stands for a frame that never moves.
    std::map<int,GfMatrix4d> binds;const int row[3]={0,1,3};
    auto add=[&](int influence,size_t p,double weight) {
        auto &bind=binds.try_emplace(influence,0.0).first->second;
        for(int r=0;r<3;++r) {
            const double k=rows[r].at(p)*weight;
            for(int c=0;c<3;++c)bind[row[r]][c]+=k*points[p][c];
            bind[row[r]][3]+=k;
        }
    };
    for(size_t p=0;p<points.size();++p) {
        if(rows[0].at(p)==0 && rows[1].at(p)==0 && rows[2].at(p)==0)continue;
        double sum=0;for(int j=0;j<slots && !indices.empty();++j)sum+=weights[p*slots+j];
        if(!(sum>0)) {add(-1,p,1);continue;}
        for(int j=0;j<slots;++j) {
            const size_t k=p*slots+j;if(weights[k]==0)continue;
            if(indices[k]<0 || size_t(indices[k])>=influences.size())throw std::runtime_error("invalid attachment influence index");
            add(indices[k],p,weights[k]);
        }
    }
    if(first!=GfMatrix4d(0.0))binds.try_emplace(0,0.0).first->second+=first;
    SdfPathVector providers;VtMatrix4dArray matrices;
    if(binds.size()==1 && binds.count(-1))return {{},binds.at(-1),{}};
    for(const auto &entry:binds) {providers.push_back(entry.first<0?Identity():influences[entry.first]);matrices.push_back(entry.second);}
    return Sum(providers,matrices);
}
NativeNumber NativeNodes::Component(const NativeMatrix &m,int axis) {
    if(axis<0 || axis>2)throw std::runtime_error("invalid translation axis");
    if(m.path.IsEmpty())return Fixed(m.value.ExtractTranslation()[axis]);
    GfMatrix4d select(0.0);select[axis][0]=select[3][3]=1;
    const auto result=Position(Product({Times(m),Times(select)}));return {result.path,0,result.providers,true,true};
}
NativeNumber NativeNodes::Distance(const NativeMatrix &a,const NativeMatrix &b) {
    const auto delta=Difference(Position(a),Position(b));
    if(delta.path.IsEmpty())return Fixed(delta.value.ExtractTranslation().GetLength());
    // Along a Y axis turned towards it, the offset has the distance as its Y.
    auto track=Define("RigExecConstraintFrame","track");const auto source=Provider(delta);SdfPathVector providers{source};
    track.CreateAttribute(TfToken("inputs:operation"),SdfValueTypeNames->Token,SdfVariabilityUniform).Set(TfToken("DAMPED_TRACK"));
    track.CreateRelationship(TfToken("rigExec:source")).SetTargets({source});
    return Component(Product({Times(delta),Times(Inverse(Output(track,providers)))}),1);
}
NativeMatrix NativeNodes::Difference(const NativeMatrix &a,const NativeMatrix &b) {
    GfMatrix4d negate(1);negate.SetScale(-1);return Product({Times(a),Times(Position(Product({Times(b),Times(negate)})))});
}
NativeMatrix NativeNodes::Scaled(const NativeMatrix &position,const NativeNumber &by) {
    // Turning X into the last coordinate makes the next translation count
    // that many times.
    GfMatrix4d carry(0.0);carry[0][3]=1;return Position(Product({Times(Along(by,0)),Times(carry),Times(position)}));
}
NativeNumber NativeNodes::Reciprocal(const NativeNumber &n) {
    // n/(n*n+tiny) is 1/n, and zero at zero like Maya's guarded division.
    const auto square=Math(NativeOp::MultiplyAdd,n,n,Fixed(1e-24));GfMatrix4d pick(0.0);pick[3][0]=pick[3][3]=1;
    const auto inverse=Position(Product({Times(pick),Times(Inverse(ScaleMatrix({square,Fixed(1),Fixed(1)})))}));
    return Math(NativeOp::MultiplyAdd,n,NativeNumber{inverse.path,0,inverse.providers,true,true});
}
NativeMatrix NativeNodes::Along(const NativeNumber &n,int axis) {
    if(Constant(n)) {GfVec3d v(0);v[axis]=n.value;return {{},Translation(v),{}};}
    if(!n.framed) {NativeFactor f{NativeFactor::Translate};f.channels[axis]=n;return Product({f});}
    const NativeMatrix m{n.path,GfMatrix4d(1),n.providers};if(axis==0)return m;
    GfMatrix4d select(0.0);select[0][axis]=select[3][3]=1;return Position(Product({Times(m),Times(select)}));
}
NativeNumber NativeNodes::Number(const std::vector<Step> &steps) {
    auto prim=Define("Scope","number");
    auto value=prim.CreateAttribute(TfToken("maya:value"),SdfValueTypeNames->Double);value.Set(0.0);
    NativeNumber result{value.GetPath()};TfTokenVector order;
    for(const auto &step:steps) {
        const std::string operation=step.operation;
        if(operation=="blend" && Constant(step.value)) {value.Set(step.value.value);continue;}
        const TfToken name("step_"+std::to_string(order.size()));order.push_back(name);
        auto mover=stage->DefinePrim(prim.GetPath().AppendChild(name),TfToken("RigExecFloatMathMover"));mover.ApplyAPI(TfToken("RigExecMoverAPI"));
        mover.CreateRelationship(TfToken("rigExec:moves")).SetTargets({value.GetPath()});
        mover.CreateAttribute(TfToken("rigExec:operation"),SdfValueTypeNames->Token,SdfVariabilityUniform).Set(TfToken(operation));
        auto set=[&](const char *input,const NativeNumber &n) {
            auto attribute=mover.CreateAttribute(TfToken(input),SdfValueTypeNames->Float);
            if(Constant(n))attribute.Set(float(n.value));else Connect(attribute,Property(n).path,true);
        };
        if(operation=="curve") {
            mover.CreateAttribute(TfToken("inputs:keys"),SdfValueTypeNames->Float2Array).Set(VtVec2fArray{{0,0},{1,1}});
            mover.CreateAttribute(TfToken("inputs:tangents"),SdfValueTypeNames->Float2Array).Set(VtVec2fArray{{0,0},{0,0}});
        } else if(operation=="clamp") {set("inputs:min",Fixed(step.min));set("inputs:max",Fixed(step.max));}
        else if(operation=="remap") {set("inputs:min",Fixed(0));set("inputs:max",step.value);}
        else set("inputs:value",step.value);
    }
    // The last sibling runs first.
    std::reverse(order.begin(),order.end());prim.SetChildrenReorder(order);return result;
}
NativeNumber NativeNodes::Property(const NativeNumber &n) {
    if(Constant(n) || n.framed || (n.factor==1 && n.value==0))return n;
    const auto key=Key(n);if(numbers.count(key))return numbers.at(key);
    std::vector<Step> steps{{"blend",NativeNumber{n.path}}};
    if(n.factor!=1)steps.push_back({"multiply",Fixed(n.factor)});
    if(n.value!=0)steps.push_back({"add",Fixed(n.value)});
    return numbers[key]=Number(steps);
}
NativeNumber NativeNodes::GreaterThan(const NativeNumber &a,const NativeNumber &b) {
    const auto excess=Number({{"blend",b},{"multiply",Fixed(-1)},{"add",a},{"clamp",{},0,std::numeric_limits<float>::max()}});
    // A positive number over itself is one; an empty range maps to zero.
    return Number({{"blend",excess},{"remap",excess}});
}
NativeNumber NativeNodes::Math(NativeOp op,NativeNumber a,NativeNumber b,NativeNumber c) {
    if(!a.valid || !b.valid || !c.valid)return Invalid();
    if(Constant(a) && Constant(b) && Constant(c)) {auto r=Fixed(Evaluate(op,a.value,b.value,c.value));r.valid=std::isfinite(r.value);return r;}
    if(a.framed || b.framed || c.framed)return FramedMath(op,a,b,c);
    const auto minus=Fixed(-1),one=Fixed(1);
    switch(op) {
    case NativeOp::MultiplyAdd: {
        if(Constant(a))std::swap(a,b);
        if(!Constant(b)) {
            std::vector<Step> steps{{"blend",a},{"multiply",b}};if(!Constant(c) || c.value!=0)steps.push_back({"add",c});return Number(steps);
        }
        a=Shifted(a,b.value,0);if(Constant(c))return Shifted(a,1,c.value);
        return Constant(a)?Shifted(c,1,a.value):Number({{"blend",a},{"add",c}});
    }
    case NativeOp::Lerp:return Number({{"blend",Math(NativeOp::MultiplyAdd,b,minus,a)},{"multiply",c},{"add",b}});
    case NativeOp::Divide:case NativeOp::FloatDivide:
        if(Constant(b))return b.value==0?Fixed(0):Shifted(a,1/b.value,0);
        return Number({{"blend",a},{"remap",b}});
    case NativeOp::Power: {
        if(!Constant(b) || b.value<1 || b.value>8 || std::floor(b.value)!=b.value)return Invalid();
        std::vector<Step> steps{{"blend",a}};for(int i=1;i<int(b.value);++i)steps.push_back({"multiply",a});return Number(steps);
    }
    case NativeOp::FloatAdd:return Math(NativeOp::MultiplyAdd,a,one,b);
    case NativeOp::FloatSubtract:return Math(NativeOp::MultiplyAdd,b,minus,a);
    case NativeOp::FloatMultiply:return Math(NativeOp::MultiplyAdd,a,b,{});
    case NativeOp::Clamp01:return Number({{"blend",a},{"clamp",{},0,1}});
    case NativeOp::Smooth:return Number({{"blend",a},{"curve",{}}});
    case NativeOp::Greater:return GreaterThan(a,b);
    case NativeOp::Float:return a;
    default:return Comparison(op,a,b);
    }
}
NativeNumber NativeNodes::Comparison(NativeOp op,const NativeNumber &a,const NativeNumber &b) {
    const auto minus=Fixed(-1),one=Fixed(1);auto negated=[&](const NativeNumber &n) {return Math(NativeOp::MultiplyAdd,n,minus,one);};
    switch(op) {
    case NativeOp::Less:return Math(NativeOp::Greater,b,a);
    case NativeOp::AtLeast:case NativeOp::GreaterEqual:return negated(Math(NativeOp::Greater,b,a));
    case NativeOp::LessEqual:return negated(Math(NativeOp::Greater,a,b));
    case NativeOp::NotEqual:return Math(NativeOp::FloatAdd,Math(NativeOp::Greater,a,b),Math(NativeOp::Greater,b,a));
    case NativeOp::Equal:return negated(Math(NativeOp::NotEqual,a,b));
    default:return Invalid();
    }
}
// Numbers measured on frames stay translations: adding is a product of two
// translations, and a constant that turns X into the last coordinate makes
// the product of two of them multiply.
NativeNumber NativeNodes::FramedMath(NativeOp op,const NativeNumber &a,const NativeNumber &b,const NativeNumber &c) {
    auto wrap=[](const NativeMatrix &m) {return NativeNumber{m.path,m.path.IsEmpty()?m.value.ExtractTranslation()[0]:0,m.providers,true,!m.path.IsEmpty()};};
    auto add=[&](const NativeNumber &x,const NativeNumber &y) {
        if(!x.valid || !y.valid)return Invalid();
        return wrap(Product({Times(Along(x,0)),Times(Along(y,0))}));
    };
    auto multiply=[&](const NativeNumber &x,const NativeNumber &y) {
        if(!x.valid || !y.valid)return Invalid();
        return wrap(Scaled(Along(y,0),x));
    };
    const auto one=Fixed(1),minus=Fixed(-1);
    switch(op) {
    case NativeOp::MultiplyAdd: {
        const auto product=Constant(b) && b.value==1?a:Constant(a) && a.value==1?b:multiply(a,b);
        return Constant(c) && c.value==0?product:add(product,c);
    }
    case NativeOp::Lerp:return add(multiply(a,c),multiply(b,Math(NativeOp::MultiplyAdd,c,Fixed(-1),one)));
    case NativeOp::Divide:case NativeOp::FloatDivide:return multiply(a,b.framed?Reciprocal(b):Math(op,one,b));
    case NativeOp::Power: {
        if(!Constant(b) || b.value<1 || b.value>8 || std::floor(b.value)!=b.value)return Invalid();
        auto result=a;for(int i=1;i<int(b.value);++i)result=multiply(result,a);return result;
    }
    case NativeOp::FloatAdd:return add(a,b);
    case NativeOp::FloatSubtract:return add(a,multiply(b,Fixed(-1)));
    case NativeOp::FloatMultiply:return multiply(a,b);
    case NativeOp::Clamp01: {
        auto node=Define("RigExecConstraintFrame","clamp");const auto source=Provider(Along(a,0));
        node.CreateAttribute(TfToken("inputs:operation"),SdfValueTypeNames->Token,SdfVariabilityUniform).Set(TfToken("TRANSFORM_LOCATION"));
        node.CreateAttribute(TfToken("inputs:mapMix"),SdfValueTypeNames->Token,SdfVariabilityUniform).Set(TfToken("REPLACE"));
        node.CreateRelationship(TfToken("rigExec:source")).SetTargets({source});return wrap(Output(node,{source}));
    }
    case NativeOp::Smooth:return multiply(multiply(a,a),Math(NativeOp::MultiplyAdd,a,Fixed(-2),Fixed(3)));
    case NativeOp::Float:return a;
    // A clamped ramp 1e-9 wide stands for the step.
    case NativeOp::Greater:return Math(NativeOp::Clamp01,multiply(Math(NativeOp::MultiplyAdd,b,minus,a),Fixed(1e9)));
    default:return Comparison(op,a,b);
    }
}
}
