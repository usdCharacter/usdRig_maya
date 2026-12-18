#pragma once
// Writes Maya's matrix and number arithmetic as chains of the engine's own
// frame expressions and number movers. No computation of our own runs.
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/usd/usd/stage.h"
#include <array>
#include <map>
#include <string>
#include <vector>
namespace usdMayaRig {
PXR_NAMESPACE_USING_DIRECTIVE
// A matrix a frame expression publishes at `path`, or the constant `value`
// when the path is empty. `providers` are the frames it was read from.
struct NativeMatrix {
    SdfPath path;
    GfMatrix4d value{1};
    SdfPathVector providers;
};
// A number: the constant `value`, or a channel or number property at `path`
// times `factor` plus `value`, or, when `framed`, the X translation of the
// matrix at `path`. A number measured on
// evaluated frames exists only as a matrix: no engine node reads a matrix
// component into a number property.
struct NativeNumber {
    SdfPath path;
    double value=0;
    SdfPathVector providers;
    bool valid=true,framed=false;
    double factor=1;
};
// One factor of a row-vector matrix product.
struct NativeFactor {
    enum Kind { Matrix,Frame,InverseFrame,Scale,RotateX,RotateY,RotateZ,Translate } kind;
    NativeMatrix matrix;                    // Matrix
    SdfPath frame;                          // Frame, InverseFrame
    std::array<NativeNumber,3> channels{};  // Scale, Translate; [0] of a rotation, in degrees
};
NativeFactor Times(const GfMatrix4d &m);
NativeFactor Times(const NativeMatrix &m);
NativeFactor FrameOf(const SdfPath &provider);
NativeFactor InverseFrameOf(const SdfPath &provider);
// Mirrors the arithmetic modes of the translated utility nodes.
enum class NativeOp { MultiplyAdd,Lerp,Divide,Power,FloatAdd,FloatSubtract,FloatMultiply,FloatDivide,Clamp01,Smooth,AtLeast,Equal,NotEqual,Greater,GreaterEqual,Less,LessEqual,Float };

class NativeNodes {
public:
    explicit NativeNodes(UsdStageRefPtr s):stage(std::move(s)) {}
    // Product of the factors, left to right. Frames are evaluated providers.
    NativeMatrix Product(const std::vector<NativeFactor> &factors);
    // m's translation with no rotation or scale; m may be singular or carry any last column.
    NativeMatrix Position(const NativeMatrix &m);
    NativeMatrix Inverse(const NativeMatrix &m);
    // Sum of binds[i]*frame(providers[i])*weights[i], divided by the weights' sum.
    NativeMatrix Sum(const SdfPathVector &providers,const VtMatrix4dArray &binds,VtDoubleArray weights={});
    // Scale matrix whose zero factors become Maya's 1e-12.
    NativeMatrix NonzeroScale(const std::array<NativeNumber,3> &scale);
    NativeMatrix ScaleMatrix(const std::array<NativeNumber,3> &scale);
    // Orthonormal frame at m's translation: axis `tangent` along row 0,
    // axis `normal` along row 0 x row 1, the third completing a right-handed frame.
    NativeMatrix OrthonormalFrame(const NativeMatrix &m,int normal,int tangent);
    // Matrix whose rows 0, 1 and 3 are weighted sums of linearly skinned points.
    // rows[r][p] weighs point p; points with no skin weight stay in place.
    // `first` is added to the bind matrix of the first influence.
    NativeMatrix SkinnedRows(const std::vector<GfVec3d> &points,const SdfPathVector &influences,const std::vector<int> &indices,
        const std::vector<float> &weights,int slots,const std::array<std::vector<double>,3> &rows,const GfMatrix4d &first=GfMatrix4d(0.0));
    NativeNumber Component(const NativeMatrix &m,int axis);
    NativeNumber Distance(const NativeMatrix &a,const NativeMatrix &b);
    // A position, as a translation matrix, times a number.
    NativeMatrix Scaled(const NativeMatrix &position,const NativeNumber &by);
    // a-b, for two translation matrices.
    NativeMatrix Difference(const NativeMatrix &a,const NativeMatrix &b);
    NativeNumber Math(NativeOp op,NativeNumber a,NativeNumber b={},NativeNumber c={});
    // The property holding the number, writing the movers it needs.
    NativeNumber Property(const NativeNumber &n);
    // Translation by a number along one axis.
    NativeMatrix Along(const NativeNumber &n,int axis);
    // A provider whose frame is m. Its rest frame is identity.
    SdfPath Provider(const NativeMatrix &m);
    void Drive(UsdPrim provider,const NativeMatrix &m);
    static void Connect(UsdAttribute attribute,const SdfPath &source,bool number);
private:
    struct Step { const char *operation;NativeNumber value;double min=0,max=1; };
    UsdPrim Define(const char *type,const char *name);
    NativeMatrix Output(UsdPrim node,SdfPathVector providers);
    void Set(UsdPrim node,const char *name,const NativeMatrix &m,SdfPathVector *providers);
    void Channels(UsdPrim node,char channel,const std::array<NativeNumber,3> &values,SdfPathVector *providers);
    NativeNumber Number(const std::vector<Step> &steps);
    NativeNumber GreaterThan(const NativeNumber &a,const NativeNumber &b);
    NativeNumber Comparison(NativeOp op,const NativeNumber &a,const NativeNumber &b);
    NativeNumber Reciprocal(const NativeNumber &n);
    NativeNumber FramedMath(NativeOp op,const NativeNumber &a,const NativeNumber &b,const NativeNumber &c);
    SdfPath Identity();
    UsdStageRefPtr stage;
    std::map<std::string,SdfPath> frames;
    std::map<std::string,NativeMatrix> scales;
    std::map<std::string,NativeNumber> numbers;
    SdfPath identity;
    int serial=0;
};
}
