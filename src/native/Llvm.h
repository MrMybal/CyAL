#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
// The functions of LLVM-C.dll in use, declared here and found when they are first needed: neither
// the headers of LLVM nor its library take part in the build of CyAL. The C interface of LLVM
// keeps its meaning within a version, and only the pinned version is accepted.
namespace cyal::native::llvm {
struct ContextObject;
struct ModuleObject;
struct TypeObject;
struct ValueObject;
struct BlockObject;
struct BuilderObject;
struct BufferObject;
struct AttributeObject;
struct TargetObject;
struct MachineObject;
struct LayoutObject;
struct OptionsObject;
struct ErrorObject;
struct DiagnosticObject;
struct JitObject;
struct JitBuilderObject;
struct SessionObject;
struct DylibObject;
struct ObjectLayerObject;
using Context = ContextObject*;
using Module = ModuleObject*;
using Type = TypeObject*;
using Value = ValueObject*;
using Block = BlockObject*;
using Builder = BuilderObject*;
using Buffer = BufferObject*;
using Attribute = AttributeObject*;
using Target = TargetObject*;
using Machine = MachineObject*;
using Layout = LayoutObject*;
using Options = OptionsObject*;
using Error = ErrorObject*;
using Diagnostic = DiagnosticObject*;
using Jit = JitObject*;
using JitBuilder = JitBuilderObject*;
using Session = SessionObject*;
using Dylib = DylibObject*;
using ObjectLayer = ObjectLayerObject*;
using Bool = int;
// The values of the enumerations of LLVM 18, under their names.
enum Linkage { ExternalLinkage = 0, InternalLinkage = 8, PrivateLinkage = 9 };
enum UnnamedAddress { GlobalUnnamedAddress = 2 };
enum IntPredicate { IntEQ = 32, IntNE = 33, IntSGT = 38, IntSLT = 40, IntSLE = 41 };
enum RealPredicate { RealOEQ = 1, RealOGT = 2, RealOLT = 4, RealOLE = 5, RealUNE = 14 };
enum CodeGenOptLevel { CodeGenLevelDefault = 2 };
enum RelocMode { RelocPIC = 2 };
enum CodeModel { CodeModelDefault = 0 };
enum CodeGenFileType { AssemblyFile = 0, ObjectFile = 1 };
enum VerifierFailureAction { ReturnStatusAction = 2 };
inline constexpr unsigned functionIndex = ~0u; // Of the attributes of a function itself.

// result, name without LLVM, parameters
#define CYAL_LLVM_FUNCTIONS(F)                                                                     \
    F(void, GetVersion, (unsigned*, unsigned*, unsigned*))                                         \
    F(void, DisposeMessage, (char*))                                                               \
    F(char*, GetErrorMessage, (Error))                                                             \
    F(void, DisposeErrorMessage, (char*))                                                          \
    F(void, InitializeX86TargetInfo, ())                                                           \
    F(void, InitializeX86Target, ())                                                               \
    F(void, InitializeX86TargetMC, ())                                                             \
    F(void, InitializeX86AsmPrinter, ())                                                           \
    F(void, InitializeX86AsmParser, ())                                                            \
    F(Context, ContextCreate, ())                                                                  \
    F(void, ContextDispose, (Context))                                                             \
    F(void, ContextSetDiagnosticHandler, (Context, void (*)(Diagnostic, void*), void*))            \
    F(char*, GetDiagInfoDescription, (Diagnostic))                                                 \
    F(int, GetDiagInfoSeverity, (Diagnostic))                                                      \
    F(Buffer, CreateMemoryBufferWithMemoryRange, (const char*, std::size_t, const char*, Bool))    \
    F(Buffer, CreateMemoryBufferWithMemoryRangeCopy, (const char*, std::size_t, const char*))      \
    F(const char*, GetBufferStart, (Buffer))                                                       \
    F(std::size_t, GetBufferSize, (Buffer))                                                        \
    F(void, DisposeMemoryBuffer, (Buffer))                                                         \
    F(Bool, ParseBitcodeInContext2, (Context, Buffer, Module*))                                    \
    F(void, DisposeModule, (Module))                                                               \
    F(Bool, VerifyModule, (Module, VerifierFailureAction, char**))                                 \
    F(char*, PrintModuleToString, (Module))                                                        \
    F(Layout, GetModuleDataLayout, (Module))                                                       \
    F(unsigned long long, ABISizeOfType, (Layout, Type))                                           \
    F(Type, Int8TypeInContext, (Context))                                                          \
    F(Type, Int32TypeInContext, (Context))                                                         \
    F(Type, Int64TypeInContext, (Context))                                                         \
    F(Type, FloatTypeInContext, (Context))                                                         \
    F(Type, DoubleTypeInContext, (Context))                                                        \
    F(Type, VoidTypeInContext, (Context))                                                          \
    F(Type, PointerTypeInContext, (Context, unsigned))                                             \
    F(Type, StructTypeInContext, (Context, Type*, unsigned, Bool))                                 \
    F(Type, ArrayType2, (Type, std::uint64_t))                                                     \
    F(Type, FunctionType, (Type, Type*, unsigned, Bool))                                           \
    F(Type, TypeOf, (Value))                                                                       \
    F(Type, GlobalGetValueType, (Value))                                                           \
    F(Value, ConstInt, (Type, unsigned long long, Bool))                                           \
    F(Value, ConstReal, (Type, double))                                                            \
    F(Value, ConstNull, (Type))                                                                    \
    F(Value, ConstStringInContext, (Context, const char*, unsigned, Bool))                         \
    F(Value, ConstArray2, (Type, Value*, std::uint64_t))                                           \
    F(Value, ConstStructInContext, (Context, Value*, unsigned, Bool))                              \
    F(Value, GetNamedFunction, (Module, const char*))                                              \
    F(Value, GetNamedGlobal, (Module, const char*))                                                \
    F(Value, GetFirstFunction, (Module))                                                           \
    F(Value, GetNextFunction, (Value))                                                             \
    F(Value, GetFirstGlobal, (Module))                                                             \
    F(Value, GetNextGlobal, (Value))                                                               \
    F(Value, AddFunction, (Module, const char*, Type))                                             \
    F(Value, AddGlobal, (Module, Type, const char*))                                               \
    F(Bool, IsDeclaration, (Value))                                                                \
    F(int, GetLinkage, (Value))                                                                    \
    F(void, SetLinkage, (Value, Linkage))                                                          \
    F(void, SetGlobalConstant, (Value, Bool))                                                      \
    F(void, SetUnnamedAddress, (Value, UnnamedAddress))                                            \
    F(Value, GetInitializer, (Value))                                                              \
    F(void, SetInitializer, (Value, Value))                                                        \
    F(Value, GetOperand, (Value, unsigned))                                                        \
    F(const char*, GetValueName2, (Value, std::size_t*))                                           \
    F(Value, GetParam, (Value, unsigned))                                                          \
    F(Attribute, GetStringAttributeAtIndex, (Value, unsigned, const char*, unsigned))              \
    F(unsigned, GetEnumAttributeKindForName, (const char*, std::size_t))                           \
    F(Attribute, GetEnumAttributeAtIndex, (Value, unsigned, unsigned))                             \
    F(Attribute, CreateEnumAttribute, (Context, unsigned, std::uint64_t))                          \
    F(void, AddAttributeAtIndex, (Value, unsigned, Attribute))                                     \
    F(Block, AppendBasicBlockInContext, (Context, Value, const char*))                             \
    F(Block, GetFirstBasicBlock, (Value))                                                          \
    F(Block, GetNextBasicBlock, (Block))                                                           \
    F(Value, GetBasicBlockTerminator, (Block))                                                     \
    F(Value, GetFirstInstruction, (Block))                                                         \
    F(Value, GetNextInstruction, (Value))                                                          \
    F(Value, IsACallInst, (Value))                                                                 \
    F(Value, IsAFunction, (Value))                                                                 \
    F(Value, IsAConstantInt, (Value))                                                              \
    F(unsigned long long, ConstIntGetZExtValue, (Value))                                           \
    F(Value, GetCalledValue, (Value))                                                              \
    F(Builder, CreateBuilderInContext, (Context))                                                  \
    F(void, DisposeBuilder, (Builder))                                                             \
    F(void, PositionBuilderAtEnd, (Builder, Block))                                                \
    F(Block, GetInsertBlock, (Builder))                                                            \
    F(Value, BuildRetVoid, (Builder))                                                              \
    F(Value, BuildRet, (Builder, Value))                                                           \
    F(Value, BuildBr, (Builder, Block))                                                            \
    F(Value, BuildCondBr, (Builder, Value, Block, Block))                                          \
    F(Value, BuildSwitch, (Builder, Value, Block, unsigned))                                       \
    F(void, AddCase, (Value, Value, Block))                                                        \
    F(Value, BuildAlloca, (Builder, Type, const char*))                                            \
    F(void, SetAlignment, (Value, unsigned))                                                       \
    F(Value, BuildLoad2, (Builder, Type, Value, const char*))                                      \
    F(Value, BuildStore, (Builder, Value, Value))                                                  \
    F(Value, BuildInBoundsGEP2, (Builder, Type, Value, Value*, unsigned, const char*))             \
    F(Value, BuildMemCpy, (Builder, Value, unsigned, Value, unsigned, Value))                      \
    F(Value, BuildFNeg, (Builder, Value, const char*))                                             \
    F(Value, BuildFAdd, (Builder, Value, Value, const char*))                                      \
    F(Value, BuildFSub, (Builder, Value, Value, const char*))                                      \
    F(Value, BuildFMul, (Builder, Value, Value, const char*))                                      \
    F(Value, BuildFDiv, (Builder, Value, Value, const char*))                                      \
    F(Value, BuildNeg, (Builder, Value, const char*))                                              \
    F(Value, BuildAdd, (Builder, Value, Value, const char*))                                       \
    F(Value, BuildSub, (Builder, Value, Value, const char*))                                       \
    F(Value, BuildMul, (Builder, Value, Value, const char*))                                       \
    F(Value, BuildSIToFP, (Builder, Value, Type, const char*))                                     \
    F(Value, BuildFPTrunc, (Builder, Value, Type, const char*))                                    \
    F(Value, BuildFPExt, (Builder, Value, Type, const char*))                                      \
    F(Value, BuildZExt, (Builder, Value, Type, const char*))                                       \
    F(Value, BuildTrunc, (Builder, Value, Type, const char*))                                      \
    F(Value, BuildNot, (Builder, Value, const char*))                                              \
    F(Value, BuildOr, (Builder, Value, Value, const char*))                                        \
    F(Value, BuildNUWAdd, (Builder, Value, Value, const char*))                                    \
    F(Value, BuildFCmp, (Builder, RealPredicate, Value, Value, const char*))                       \
    F(Value, BuildSelect, (Builder, Value, Value, Value, const char*))                             \
    F(Value, BuildICmp, (Builder, IntPredicate, Value, Value, const char*))                        \
    F(Value, BuildPhi, (Builder, Type, const char*))                                               \
    F(void, AddIncoming, (Value, Value*, Block*, unsigned))                                        \
    F(Value, BuildCall2, (Builder, Type, Value, Value*, unsigned, const char*))                    \
    F(Bool, GetTargetFromTriple, (const char*, Target*, char**))                                   \
    F(Machine, CreateTargetMachine,                                                                \
      (Target, const char*, const char*, const char*, CodeGenOptLevel, RelocMode, CodeModel))      \
    F(void, DisposeTargetMachine, (Machine))                                                       \
    F(Bool, TargetMachineEmitToMemoryBuffer, (Machine, Module, CodeGenFileType, char**, Buffer*))  \
    F(Options, CreatePassBuilderOptions, ())                                                       \
    F(void, DisposePassBuilderOptions, (Options))                                                  \
    F(void, PassBuilderOptionsSetSLPVectorization, (Options, Bool))                                \
    F(Error, RunPasses, (Module, const char*, Machine, Options))                                   \
    F(JitBuilder, OrcCreateLLJITBuilder, ())                                                       \
    F(void, OrcLLJITBuilderSetObjectLinkingLayerCreator,                                           \
      (JitBuilder, ObjectLayer(*)(void*, Session, const char*), void*))                            \
    F(Error, OrcCreateLLJIT, (Jit*, JitBuilder))                                                   \
    F(Error, OrcDisposeLLJIT, (Jit))                                                               \
    F(Session, OrcLLJITGetExecutionSession, (Jit))                                                 \
    F(void, OrcExecutionSessionSetErrorReporter, (Session, void (*)(void*, Error), void*))         \
    F(Dylib, OrcLLJITGetMainJITDylib, (Jit))                                                       \
    F(Error, OrcLLJITAddObjectFile, (Jit, Dylib, Buffer))                                          \
    F(Error, OrcLLJITLookup, (Jit, std::uint64_t*, const char*))                                   \
    F(ObjectLayer, OrcCreateRTDyldObjectLinkingLayerWithMCJITMemoryManagerLikeCallbacks,           \
      (Session, void*, void* (*)(void*), void (*)(void*),                                          \
       std::uint8_t* (*)(void*, std::uintptr_t, unsigned, unsigned, const char*),                  \
       std::uint8_t* (*)(void*, std::uintptr_t, unsigned, unsigned, const char*, Bool),            \
       Bool (*)(void*, char**), void (*)(void*)))

struct Api {
#define DECLARE(result, name, parameters) result(*name) parameters = nullptr;
    CYAL_LLVM_FUNCTIONS(DECLARE)
#undef DECLARE
};
// Loaded once, for good. Null with a reason. LLVM-C.dll is searched beside the program, then
// where the build found LLVM.
[[nodiscard]] const Api* load(std::string& error);
// Folder of the running program.
[[nodiscard]] std::filesystem::path programFolder();
// Takes the message of an error, and frees it. Empty without an error.
[[nodiscard]] std::string message(const Api&, Error);
} // namespace cyal::native::llvm
