#include "llvm/ADT/StringRef.h"
#include "llvm/IR/DebugLoc.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/IR/Type.h"
#include "llvm/Transforms/Utils/Cloning.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Passes/PassPlugin.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdlib>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

using namespace llvm;

namespace {

struct Target {
  std::string file;
  unsigned line = 0;
  std::string kind;
  std::string name;
  std::string action;
  uint64_t bytes = 0;
  int mode = 0; // 0=underflow（页首）, 1=overflow（页尾）
  bool matched = false;
};

std::string config_path() {
  const char *env = std::getenv("QS_TARGET_CONFIG");
  return env ? env : "config/targets.json";
}

std::string log_path() {
  const char *env = std::getenv("QS_PASS_LOG");
  return env ? env : "logs/pass.log";
}

void log_event(const std::string &message) {
  std::ofstream out(log_path(), std::ios::app);
  out << "[pass] " << message << "\n";
  errs() << "[pass] " << message << "\n";
}

std::vector<Target> load_targets() {
  std::ifstream in(config_path());
  std::string text((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  std::vector<Target> targets;
  std::regex object_re("\\{[^\\}]*\\}");
  std::regex file_re("\"file\"\\s*:\\s*\"([^\"]+)\"");
  std::regex line_re("\"line\"\\s*:\\s*([0-9]+)");
  std::regex kind_re("\"kind\"\\s*:\\s*\"([^\"]+)\"");
  std::regex name_re("\"name\"\\s*:\\s*\"([^\"]+)\"");
  std::regex action_re("\"action\"\\s*:\\s*\"([^\"]+)\"");
  std::regex bytes_re("\"bytes\"\\s*:\\s*([0-9]+)");
  std::regex mode_re("\"mode\"\\s*:\\s*\"([^\"]+)\"");

  for (auto it = std::sregex_iterator(text.begin(), text.end(), object_re);
       it != std::sregex_iterator(); ++it) {
    std::string obj = it->str();
    std::smatch match;
    Target target;
    if (std::regex_search(obj, match, file_re)) {
      target.file = match[1];
    }
    if (std::regex_search(obj, match, line_re)) {
      target.line = static_cast<unsigned>(std::stoul(match[1]));
    }
    if (std::regex_search(obj, match, kind_re)) {
      target.kind = match[1];
    }
    if (std::regex_search(obj, match, name_re)) {
      target.name = match[1];
    }
    if (std::regex_search(obj, match, action_re)) {
      target.action = match[1];
    }
    if (std::regex_search(obj, match, bytes_re)) {
      target.bytes = static_cast<uint64_t>(std::stoull(match[1]));
    }
    if (std::regex_search(obj, match, mode_re)) {
      std::string mode_str = match[1];
      if (mode_str == "overflow") {
        target.mode = 1;
      } else if (mode_str == "underflow") {
        target.mode = 0;
      }
    }
    if (!target.file.empty() && target.line != 0 && !target.kind.empty()) {
      targets.push_back(target);
    }
  }
  log_event("loaded targets=" + std::to_string(targets.size()) +
            " config=" + config_path());
  return targets;
}

std::string debug_file(const DebugLoc &loc) {
  if (!loc) {
    return "";
  }
  auto *scope = cast<DIScope>(loc.getScope());
  std::string file = scope->getFilename().str();
  std::string dir = scope->getDirectory().str();
  if (!dir.empty() && file.find('/') == std::string::npos) {
    return dir + "/" + file;
  }
  return file;
}

bool file_matches(StringRef actual, StringRef expected) {
  return actual.ends_with(expected) || actual == expected ||
         actual.ends_with("/" + expected.str());
}

Target *find_target(std::vector<Target> &targets, const DebugLoc &loc,
                    StringRef kind) {
  if (!loc) {
    return nullptr;
  }
  std::string file = debug_file(loc);
  unsigned line = loc.getLine();
  for (Target &target : targets) {
    if (target.kind == kind && target.line == line &&
        file_matches(file, target.file)) {
      return &target;
    }
  }
  return nullptr;
}

bool is_malloc_call(CallBase &call) {
  Function *callee = call.getCalledFunction();
  return callee && callee->getName() == "malloc";
}

Function *direct_callee(CallBase &call) {
  if (Function *callee = call.getCalledFunction()) {
    return callee;
  }
  Value *called = call.getCalledOperand();
  if (!called) {
    return nullptr;
  }
  return dyn_cast<Function>(called->stripPointerCasts());
}

bool is_free_call(CallBase &call) {
  Function *callee = call.getCalledFunction();
  return callee && callee->getName() == "free";
}

uint64_t alloca_size_bytes(const DataLayout &dl, AllocaInst &alloca) {
  Type *allocated = alloca.getAllocatedType();
  uint64_t element_size = dl.getTypeAllocSize(allocated);
  if (ConstantInt *count = dyn_cast<ConstantInt>(alloca.getArraySize())) {
    return element_size * count->getZExtValue();
  }
  return element_size;
}

std::string function_file(Function &function) {
  if (DISubprogram *subprogram = function.getSubprogram()) {
    std::string file = subprogram->getFilename().str();
    std::string dir = subprogram->getDirectory().str();
    if (!dir.empty() && file.find('/') == std::string::npos) {
      return dir + "/" + file;
    }
    return file;
  }
  return "";
}

Target *find_stack_target(std::vector<Target> &targets, AllocaInst &alloca,
                          uint64_t bytes) {
  if (Target *target = find_target(targets, alloca.getDebugLoc(), "stack")) {
    return target;
  }
  std::string file = function_file(*alloca.getFunction());
  for (Target &target : targets) {
    if (target.kind == "stack" && target.bytes == bytes &&
        file_matches(file, target.file)) {
      return &target;
    }
  }
  return nullptr;
}

std::string location_string(const DebugLoc &loc) {
  if (!loc) {
    return "<no debug loc>:0";
  }
  return debug_file(loc) + ":" + std::to_string(loc.getLine());
}

std::string sanitized_suffix(StringRef name) {
  std::string result;
  for (char c : name) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '.') {
      result.push_back(c);
    } else {
      result.push_back('_');
    }
  }
  return result.empty() ? "target" : result;
}

Function *clone_function_for_target(Module &module, Function &callee,
                                    const Target &target) {
  std::string base_name = (callee.getName() + ".qs_guarded." +
                           sanitized_suffix(target.name) + "." +
                           std::to_string(target.line))
                              .str();
  Function *clone =
      Function::Create(callee.getFunctionType(), GlobalValue::InternalLinkage,
                       base_name, &module);
  clone->copyAttributesFrom(&callee);
  clone->setLinkage(GlobalValue::InternalLinkage);
  clone->setComdat(nullptr);

  ValueToValueMapTy value_map;
  auto dest_arg = clone->arg_begin();
  for (const Argument &src_arg : callee.args()) {
    dest_arg->setName(src_arg.getName());
    value_map[&src_arg] = &*dest_arg++;
  }

  SmallVector<ReturnInst *, 8> returns;
  CloneFunctionInto(clone, &callee, value_map,
                    CloneFunctionChangeType::LocalChangesOnly, returns);
  return clone;
}

unsigned rewrite_mallocs_in_clone(Function &clone, FunctionCallee guard_malloc,
                                  Type *size_ty, LLVMContext &ctx,
                                  int mode) {
  std::vector<CallBase *> malloc_calls;
  for (Instruction &instruction : instructions(clone)) {
    if (auto *call = dyn_cast<CallBase>(&instruction)) {
      if (is_malloc_call(*call)) {
        malloc_calls.push_back(call);
      }
    }
  }

  for (CallBase *call : malloc_calls) {
    IRBuilder<> builder(call);
    Value *size = call->getArgOperand(0);
    if (size->getType() != size_ty) {
      size = builder.CreateZExtOrTrunc(size, size_ty);
    }
    Value *mode_val = ConstantInt::get(Type::getInt32Ty(ctx), mode);
    CallInst *replacement = builder.CreateCall(guard_malloc, {size, mode_val});
    replacement->setDebugLoc(call->getDebugLoc());
    call->replaceAllUsesWith(replacement);
    call->eraseFromParent();
  }

  return static_cast<unsigned>(malloc_calls.size());
}

struct QuickSafePass : public PassInfoMixin<QuickSafePass> {
  PreservedAnalyses run(Module &module, ModuleAnalysisManager &) {
    bool changed = false;
    std::vector<Target> targets = load_targets();
    LLVMContext &ctx = module.getContext();
    Type *size_ty = Type::getInt64Ty(ctx);
    PointerType *ptr_ty = PointerType::getUnqual(ctx);
    FunctionCallee isolated_malloc =
        module.getOrInsertFunction("qs_isolated_malloc_mode", ptr_ty, size_ty,
                                    Type::getInt32Ty(ctx));
    FunctionCallee guard_malloc =
        module.getOrInsertFunction("guard_malloc", ptr_ty, size_ty,
                                    Type::getInt32Ty(ctx));
    FunctionCallee guard_free =
        module.getOrInsertFunction("guard_free", Type::getVoidTy(ctx), ptr_ty);
    FunctionCallee qs_free =
        module.getOrInsertFunction("qs_free", Type::getVoidTy(ctx), ptr_ty);

    const DataLayout &dl = module.getDataLayout();
    std::vector<CallBase *> heap_calls;
    std::vector<CallBase *> heap_wrapper_calls;
    std::vector<CallBase *> free_calls;
    std::vector<AllocaInst *> stack_allocas;
    for (Function &function : module) {
      for (Instruction &instruction : instructions(function)) {
        if (auto *call = dyn_cast<CallBase>(&instruction)) {
          if (find_target(targets, call->getDebugLoc(), "heap")) {
            if (is_malloc_call(*call)) {
              heap_calls.push_back(call);
            } else {
              heap_wrapper_calls.push_back(call);
            }
          }
          if (is_free_call(*call)) {
            free_calls.push_back(call);
          }
        }
        if (auto *alloca = dyn_cast<AllocaInst>(&instruction)) {
          uint64_t bytes = alloca_size_bytes(dl, *alloca);
          if (find_stack_target(targets, *alloca, bytes)) {
            stack_allocas.push_back(alloca);
          }
        }
      }
    }

    for (CallBase *call : heap_calls) {
      Target *target = find_target(targets, call->getDebugLoc(), "heap");
      IRBuilder<> builder(call);
      Value *size = call->getArgOperand(0);
      if (size->getType() != size_ty) {
        size = builder.CreateZExtOrTrunc(size, size_ty);
      }
      Value *mode_val = ConstantInt::get(Type::getInt32Ty(ctx),
                                          target ? target->mode : 0);
      CallInst *replacement =
          builder.CreateCall(isolated_malloc, {size, mode_val});
      replacement->setDebugLoc(call->getDebugLoc());
      call->replaceAllUsesWith(replacement);
      call->eraseFromParent();
      if (target) {
        target->matched = true;
        log_event("rewrite heap name=" + target->name + " at " +
                  target->file + ":" + std::to_string(target->line));
      }
      changed = true;
    }

    for (CallBase *call : heap_wrapper_calls) {
      Target *target = find_target(targets, call->getDebugLoc(), "heap");
      if (!target) {
        continue;
      }

      Function *callee = direct_callee(*call);
      if (!callee) {
        log_event("clone skip name=" + target->name +
                  " reason=indirect-call at " + location_string(call->getDebugLoc()));
        continue;
      }
      if (callee->isDeclaration() || callee->empty()) {
        log_event("clone skip name=" + target->name + " callee=" +
                  callee->getName().str() + " reason=no-body at " +
                  location_string(call->getDebugLoc()));
        continue;
      }
      if (callee->isIntrinsic()) {
        log_event("clone skip name=" + target->name + " callee=" +
                  callee->getName().str() + " reason=intrinsic at " +
                  location_string(call->getDebugLoc()));
        continue;
      }

      Function *clone = clone_function_for_target(module, *callee, *target);
      unsigned rewrites = rewrite_mallocs_in_clone(
          *clone, guard_malloc, size_ty, ctx, target->mode);
      if (rewrites == 0) {
        clone->eraseFromParent();
        log_event("clone skip name=" + target->name + " callee=" +
                  callee->getName().str() + " reason=no-malloc-in-callee at " +
                  location_string(call->getDebugLoc()));
        continue;
      }

      call->setCalledFunction(clone);
      target->matched = true;
      log_event("clone heap-wrapper name=" + target->name + " at " +
                target->file + ":" + std::to_string(target->line) +
                " callsite=" + location_string(call->getDebugLoc()) +
                " callee=" + callee->getName().str() +
                " clone=" + clone->getName().str() +
                " malloc-rewrites=" + std::to_string(rewrites));
      changed = true;
    }

    for (CallBase *call : free_calls) {
      IRBuilder<> builder(call);
      Value *ptr = call->getArgOperand(0);
      CallInst *replacement = builder.CreateCall(qs_free, {ptr});
      replacement->setDebugLoc(call->getDebugLoc());
      call->replaceAllUsesWith(replacement);
      call->eraseFromParent();
      log_event("rewrite free at " + debug_file(replacement->getDebugLoc()) +
                ":" + std::to_string(replacement->getDebugLoc()
                                          ? replacement->getDebugLoc().getLine()
                                          : 0));
      changed = true;
    }

    for (AllocaInst *alloca : stack_allocas) {
      uint64_t bytes = alloca_size_bytes(dl, *alloca);
      Target *target = find_stack_target(targets, *alloca, bytes);
      IRBuilder<> builder(alloca);
      Value *size = ConstantInt::get(size_ty, bytes);
      Value *mode_val = ConstantInt::get(Type::getInt32Ty(ctx),
                                          target ? target->mode : 0);
      CallInst *replacement =
          builder.CreateCall(guard_malloc, {size, mode_val});
      replacement->setDebugLoc(alloca->getDebugLoc());
      alloca->replaceAllUsesWith(replacement);

      std::vector<ReturnInst *> returns;
      for (BasicBlock &bb : *alloca->getFunction()) {
        if (auto *ret = dyn_cast<ReturnInst>(bb.getTerminator())) {
          returns.push_back(ret);
        }
      }
      for (ReturnInst *ret : returns) {
        IRBuilder<> free_builder(ret);
        free_builder.CreateCall(guard_free, {replacement});
      }
      if (alloca->use_empty()) {
        alloca->eraseFromParent();
      }
      if (target) {
        target->matched = true;
        log_event("rewrite stack name=" + target->name + " bytes=" +
                  std::to_string(bytes) + " at " + target->file + ":" +
                  std::to_string(target->line));
      }
      changed = true;
    }

    for (const Target &target : targets) {
      if (!target.matched) {
        log_event("target-not-matched name=" + target.name + " kind=" +
                  target.kind + " at " + target.file + ":" +
                  std::to_string(target.line));
      }
    }

    return changed ? PreservedAnalyses::none() : PreservedAnalyses::all();
  }
};

} // namespace

extern "C" LLVM_ATTRIBUTE_WEAK PassPluginLibraryInfo llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "QuickSafePass", LLVM_VERSION_STRING,
          [](PassBuilder &pb) {
            pb.registerPipelineStartEPCallback(
                [](ModulePassManager &mpm, OptimizationLevel) {
                  mpm.addPass(QuickSafePass());
                });
            pb.registerFullLinkTimeOptimizationLastEPCallback(
                [](ModulePassManager &mpm, OptimizationLevel) {
                  mpm.addPass(QuickSafePass());
                });
            pb.registerPipelineParsingCallback(
                [](StringRef name, ModulePassManager &mpm,
                   ArrayRef<PassBuilder::PipelineElement>) {
                  if (name == "quick-safe-pass") {
                    mpm.addPass(QuickSafePass());
                    return true;
                  }
                  return false;
                });
          }};
}
