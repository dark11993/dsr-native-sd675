#pragma once
// A small SPIR-V module builder: just enough for the Maxwell translator. Types and constants are
// deduplicated; instructions are appended to the section they belong to and stitched together in the
// order the SPIR-V spec requires.

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "spirv.h"

namespace dsr::spv {

using Id = uint32_t;

// pvr_safe (settings.txt): plainer SPIR-V for drivers that crash compiling some legal constructs (PowerVR): no
// debug names, no Invariant decoration, function variables zeroed by stores instead of initializers.
inline bool g_safe_spirv = false;
// relaxed_fp (settings.txt, experimental): fragment shaders' float add / sub / mul / dot / min / max / clamp / mix / fma
// results are RelaxedPrecision (mediump: Adreno runs them in half precision).
inline bool g_relaxed_fp = false;
// vs_taint (settings.txt, experimental): in vertex shaders NoContraction is kept only on float ops that can reach
// gl_Position (a backward walk over the recorded operands, through variables); the rest may be fused into FMAs.
inline bool g_vs_taint = false;

class Builder {
public:
    // GLSL.std.450 opcodes used by the translator (avoids depending on the enum header's C++ form).
    enum GLSLstd450Shim : uint32_t {
        kRound = 1, kRoundEven = 2, kTrunc = 3, kFAbs = 4, kFloor = 8, kCeil = 9, kFract = 10, kSin = 13,
        kCos = 14, kExp2 = 29, kLog2 = 30, kSqrt = 31, kInverseSqrt = 32, kFMin = 37, kUMin = 38, kSMin = 39,
        kSAbsShim = 5, kFMax = 40, kUMax = 41, kSMax = 42, kFClamp = 43, kUClamp = 44, kSClamp = 45, kFMix = 46, kFma = 50,
    };

    Id NewId() { return next_id_++; }

    // ---- sections -----------------------------------------------------------------------------------------
    void Capability(SpvCapability c) {
        if (caps_.insert({c, 0}).second) Emit(capabilities_, SpvOpCapability, {uint32_t(c)});
    }
    Id ImportGlsl() {
        if (!glsl_) {
            glsl_ = NewId();
            std::vector<uint32_t> w = {glsl_};
            AppendString(w, "GLSL.std.450");
            Emit(imports_, SpvOpExtInstImport, w);
        }
        return glsl_;
    }
    void EntryPoint(SpvExecutionModel model, Id fn, const char* name, const std::vector<Id>& interface) {
        std::vector<uint32_t> w = {uint32_t(model), fn};
        AppendString(w, name);
        w.insert(w.end(), interface.begin(), interface.end());
        Emit(entry_points_, SpvOpEntryPoint, w);
    }
    void ExecutionMode(Id fn, SpvExecutionMode mode, std::initializer_list<uint32_t> args = {}) {
        std::vector<uint32_t> w = {fn, uint32_t(mode)};
        w.insert(w.end(), args.begin(), args.end());
        Emit(exec_modes_, SpvOpExecutionMode, w);
    }
    void Name(Id id, const char* name) {
        if (g_safe_spirv) return;
        std::vector<uint32_t> w = {id};
        AppendString(w, name);
        Emit(debug_, SpvOpName, w);
    }
    void Decorate(Id id, SpvDecoration d, std::initializer_list<uint32_t> args = {}) {
        std::vector<uint32_t> w = {id, uint32_t(d)};
        w.insert(w.end(), args.begin(), args.end());
        Emit(annotations_, SpvOpDecorate, w);
    }
    void MemberDecorate(Id type, uint32_t member, SpvDecoration d, std::initializer_list<uint32_t> args = {}) {
        std::vector<uint32_t> w = {type, member, uint32_t(d)};
        w.insert(w.end(), args.begin(), args.end());
        Emit(annotations_, SpvOpMemberDecorate, w);
    }

    // ---- types ---------------------------------------------------------------------------------------------
    Id TypeVoid() { return Type(SpvOpTypeVoid, {}); }
    Id TypeBool() { return Type(SpvOpTypeBool, {}); }
    Id TypeFloat() { return Type(SpvOpTypeFloat, {32}); }
    Id TypeUint() { return Type(SpvOpTypeInt, {32, 0}); }
    Id TypeInt() { return Type(SpvOpTypeInt, {32, 1}); }
    Id TypeVector(Id comp, uint32_t n) { return Type(SpvOpTypeVector, {comp, n}); }
    Id TypePointer(SpvStorageClass sc, Id t) { return Type(SpvOpTypePointer, {uint32_t(sc), t}); }
    Id TypeFunction(Id ret) { return Type(SpvOpTypeFunction, {ret}); }
    Id TypeImage(Id sampled, SpvDim dim, uint32_t depth, uint32_t arrayed) {
        return Type(SpvOpTypeImage, {sampled, uint32_t(dim), depth, arrayed, 0, 1, uint32_t(SpvImageFormatUnknown)});
    }
    Id TypeStorageImage(Id sampled, SpvDim dim, uint32_t arrayed) {
        return Type(SpvOpTypeImage, {sampled, uint32_t(dim), 0, arrayed, 0, 2, uint32_t(SpvImageFormatUnknown)});
    }
    Id TypeSampledImage(Id image) { return Type(SpvOpTypeSampledImage, {image}); }
    // Arrays and structs are not deduplicated (they carry decorations).
    Id TypeArray(Id elem, uint32_t length) {
        Id id = NewId();
        Emit(types_, SpvOpTypeArray, {id, elem, ConstUint(length)});
        return id;
    }
    Id TypeStruct(std::initializer_list<Id> members) {
        Id id = NewId();
        std::vector<uint32_t> w = {id};
        w.insert(w.end(), members.begin(), members.end());
        Emit(types_, SpvOpTypeStruct, w);
        return id;
    }

    // ---- constants -----------------------------------------------------------------------------------------
    Id ConstUint(uint32_t v) { return Const(TypeUint(), v); }
    Id ConstInt(int32_t v) { return Const(TypeInt(), uint32_t(v)); }
    Id ConstFloat(float f) {
        uint32_t v;
        memcpy(&v, &f, 4);
        return Const(TypeFloat(), v);
    }
    Id ConstFloatBits(uint32_t v) { return Const(TypeFloat(), v); }
    Id ConstBool(bool b) {
        Id& slot = b ? true_ : false_;
        if (!slot) {
            slot = NewId();
            Emit(types_, b ? SpvOpConstantTrue : SpvOpConstantFalse, {TypeBool(), slot});
        }
        return slot;
    }
    Id ConstNull(Id type) {
        auto it = nulls_.find(type);
        if (it != nulls_.end()) return it->second;
        Id id = NewId();
        Emit(types_, SpvOpConstantNull, {type, id});
        nulls_[type] = id;
        return id;
    }
    Id ConstComposite(Id type, std::initializer_list<Id> parts) {
        std::vector<uint32_t> key = {type};
        key.insert(key.end(), parts.begin(), parts.end());
        auto it = composites_.find(key);
        if (it != composites_.end()) return it->second;
        Id id = NewId();
        std::vector<uint32_t> w = {type, id};
        w.insert(w.end(), parts.begin(), parts.end());
        Emit(types_, SpvOpConstantComposite, w);
        composites_[key] = id;
        return id;
    }

    // ---- globals -------------------------------------------------------------------------------------------
    Id Variable(Id ptr_type, SpvStorageClass sc) {
        Id id = NewId();
        Emit(types_, SpvOpVariable, {ptr_type, id, uint32_t(sc)});
        return id;
    }

    // ---- function body -------------------------------------------------------------------------------------
    // Function-local variables must be at the start of the first block; they go to a separate list.
    Id LocalVariable(Id ptr_type, Id initializer = 0) {
        Id id = NewId();
        if (initializer && g_safe_spirv) {
            Emit(locals_, SpvOpVariable, {ptr_type, id, uint32_t(SpvStorageClassFunction)});
            Emit(local_inits_, SpvOpStore, {id, initializer});
        } else if (initializer)
            Emit(locals_, SpvOpVariable, {ptr_type, id, uint32_t(SpvStorageClassFunction), initializer});
        else
            Emit(locals_, SpvOpVariable, {ptr_type, id, uint32_t(SpvStorageClassFunction)});
        return id;
    }
    void Label(Id id) { Emit(body_, SpvOpLabel, {id}); }
    void Op(SpvOp op, std::initializer_list<uint32_t> w) {
        Emit(body_, op, std::vector<uint32_t>(w));
        NoteStore(op, w.begin(), w.size());
    }
    void Op(SpvOp op, const std::vector<uint32_t>& w) {
        Emit(body_, op, w);
        NoteStore(op, w.data(), w.size());
    }
    // ---- vs_taint: which results can reach gl_Position -----------------------------------------------------------
    // deps_[x] = every operand word of the instruction that defined x (literals are in there too: an extra edge only
    // makes the cone bigger, never smaller), and for a variable, the values stored into it (also through access
    // chains: root_). The walk starts at `position_var` and goes backwards; it is flow-insensitive, so a register
    // variable that feeds both the position and a varying keeps its feeding ops exact.
    bool taint_cone = false;
    Id position_var = 0;
    std::unordered_map<Id, std::vector<uint32_t>> deps_;
    std::unordered_map<Id, Id> root_;
    std::vector<Id> exact_pending_;
    // Branch conditions are roots too: a register written inside a guarded block depends on the guard, not only on the
    // value stored (the translator's control flow is forward if-blocks).
    std::vector<Id> conditions_;
    void NoteDef(SpvOp op, Id id, const uint32_t* args, size_t n) {
        if (!taint_cone) return;
        deps_[id].assign(args, args + n);
        if (op == SpvOpAccessChain && n > 0) {
            auto r = root_.find(args[0]);
            root_[id] = r != root_.end() ? r->second : args[0];
        }
    }
    void NoteStore(SpvOp op, const uint32_t* w, size_t n) {
        if (!taint_cone) return;
        if (op == SpvOpBranchConditional && n > 0) conditions_.push_back(w[0]);
        if (op != SpvOpStore || n < 2) return;
        auto r = root_.find(w[0]);
        if (r == root_.end()) {
            deps_[w[0]].push_back(w[1]);
        } else {  // through an access chain: the variable also depends on the chain (a dynamic index)
            deps_[r->second].push_back(w[1]);
            deps_[r->second].push_back(w[0]);
        }
    }
    void ResolveExact() {
        if (exact_pending_.empty()) return;
        std::unordered_set<Id> cone;
        if (position_var) {
            std::vector<Id> work = conditions_;
            work.push_back(position_var);
            while (!work.empty()) {
                const Id x = work.back();
                work.pop_back();
                if (!cone.insert(x).second) continue;
                auto it = deps_.find(x);
                if (it != deps_.end())
                    for (uint32_t d : it->second)
                        if (!cone.count(d)) work.push_back(d);
            }
        }
        for (Id id : exact_pending_)
            if (!position_var || cone.count(id)) Decorate(id, SpvDecorationNoContraction, {});
        exact_pending_.clear();
    }
    // Separate float multiplies and adds stay separate (NoContraction) when `exact_float` is set: a driver that
    // fuses them into FMAs does so differently in different shaders, so two shaders computing the same vertex
    // position no longer agree to the bit (Maxwell keeps FMUL/FADD unfused; FFMA is emitted as an explicit Fma).
    bool exact_float = false;
    void MaybeExact(SpvOp op, Id id) {
        if (exact_float && (op == SpvOpFMul || op == SpvOpFAdd || op == SpvOpFSub || op == SpvOpFNegate ||
                            op == SpvOpVectorTimesScalar || op == SpvOpDot))
        {
            if (taint_cone) exact_pending_.push_back(id);
            else Decorate(id, SpvDecorationNoContraction, {});
        }
    }
    bool relaxed_float = false;
    void MaybeRelaxed(SpvOp op, Id id) {
        if (relaxed_float && (op == SpvOpFMul || op == SpvOpFAdd || op == SpvOpFSub || op == SpvOpFNegate ||
                              op == SpvOpVectorTimesScalar || op == SpvOpDot))
            Decorate(id, SpvDecorationRelaxedPrecision, {});
    }
    Id OpResult(SpvOp op, Id type, std::initializer_list<uint32_t> args) {
        Id id = NewId();
        std::vector<uint32_t> w = {type, id};
        w.insert(w.end(), args.begin(), args.end());
        Emit(body_, op, w);
        NoteDef(op, id, args.begin(), args.size());
        MaybeExact(op, id);
        MaybeRelaxed(op, id);
        return id;
    }
    Id OpResult(SpvOp op, Id type, const std::vector<uint32_t>& args) {
        Id id = NewId();
        std::vector<uint32_t> w = {type, id};
        w.insert(w.end(), args.begin(), args.end());
        Emit(body_, op, w);
        NoteDef(op, id, args.data(), args.size());
        MaybeExact(op, id);
        MaybeRelaxed(op, id);
        return id;
    }
    Id Glsl(Id type, GLSLstd450Shim op, std::initializer_list<Id> args) {
        Id id = NewId();
        std::vector<uint32_t> w = {type, id, ImportGlsl(), uint32_t(op)};
        w.insert(w.end(), args.begin(), args.end());
        Emit(body_, SpvOpExtInst, w);
        NoteDef(SpvOpExtInst, id, args.begin(), args.size());
        if (relaxed_float && (op == kFAbs || op == kFMin || op == kFMax || op == kFClamp || op == kFMix || op == kFma ||
                              op == kFloor || op == kFract))
            Decorate(id, SpvDecorationRelaxedPrecision, {});
        return id;
    }

    // Assemble: function wrapper (void main()) around locals + body.
    std::vector<uint32_t> Finish(Id main_fn, Id first_label) {
        ResolveExact();
        std::vector<uint32_t> out = {SpvMagicNumber, 0x00010000 /* SPIR-V 1.0 */, 0x00440053 /* generator */, 0, 0};
        auto add = [&](const std::vector<uint32_t>& s) { out.insert(out.end(), s.begin(), s.end()); };
        add(capabilities_);
        add(imports_);
        std::vector<uint32_t> mm;
        Emit(mm, SpvOpMemoryModel, {uint32_t(SpvAddressingModelLogical), uint32_t(SpvMemoryModelGLSL450)});
        add(mm);
        add(entry_points_);
        add(exec_modes_);
        add(debug_);
        add(annotations_);
        Id void_t = TypeVoid();
        Id fn_t = TypeFunction(void_t);
        add(types_);
        std::vector<uint32_t> fn;
        Emit(fn, SpvOpFunction, {void_t, main_fn, uint32_t(SpvFunctionControlMaskNone), fn_t});
        Emit(fn, SpvOpLabel, {first_label});
        fn.insert(fn.end(), locals_.begin(), locals_.end());
        fn.insert(fn.end(), local_inits_.begin(), local_inits_.end());
        fn.insert(fn.end(), body_.begin(), body_.end());
        Emit(fn, SpvOpFunctionEnd, {});
        add(fn);
        out[3] = next_id_;  // bound
        return out;
    }


private:
    static void Emit(std::vector<uint32_t>& s, SpvOp op, const std::vector<uint32_t>& w) {
        s.push_back((uint32_t(w.size() + 1) << 16) | uint32_t(op));
        s.insert(s.end(), w.begin(), w.end());
    }
    static void AppendString(std::vector<uint32_t>& w, const char* str) {
        size_t n = strlen(str) + 1;
        size_t words = (n + 3) / 4;
        size_t at = w.size();
        w.resize(at + words, 0);
        memcpy(&w[at], str, n);
    }
    Id Type(SpvOp op, std::initializer_list<uint32_t> args) {
        std::vector<uint32_t> key = {uint32_t(op)};
        key.insert(key.end(), args.begin(), args.end());
        auto it = types_map_.find(key);
        if (it != types_map_.end()) return it->second;
        Id id = NewId();
        std::vector<uint32_t> w = {id};
        w.insert(w.end(), args.begin(), args.end());
        Emit(types_, op, w);
        types_map_[key] = id;
        return id;
    }
    Id Const(Id type, uint32_t v) {
        auto key = std::make_pair(type, v);
        auto it = consts_.find(key);
        if (it != consts_.end()) return it->second;
        Id id = NewId();
        Emit(types_, SpvOpConstant, {type, id, v});
        consts_[key] = id;
        return id;
    }

    Id next_id_ = 1;
    Id glsl_ = 0, true_ = 0, false_ = 0;
    std::map<uint32_t, int> caps_;
    std::map<std::vector<uint32_t>, Id> types_map_, composites_;
    std::map<Id, Id> nulls_;
    std::map<std::pair<Id, uint32_t>, Id> consts_;
    std::vector<uint32_t> local_inits_;  // g_safe_spirv: the locals' initial values, stored first thing
    std::vector<uint32_t> capabilities_, imports_, entry_points_, exec_modes_, debug_, annotations_, types_, locals_,
        body_;
};

}  // namespace dsr::spv
