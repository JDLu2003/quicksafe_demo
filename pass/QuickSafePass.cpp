#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/SmallString.h"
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
#include "llvm/Support/Path.h"

#include <cstdlib>
#include <fstream>
#include <regex>
#include <string>
#include <unordered_map>
#include <vector>

using namespace llvm;

#ifndef QUICKSAFE_PLUGIN_NAME
#define QUICKSAFE_PLUGIN_NAME "QuickSafePass"
#endif

namespace {

struct Target {
  std::string file;
  unsigned line = 0;
  std::string kind;
  std::string name;
  std::string action;
  std::string backend;
  uint64_t bytes = 0;
  int mode = 0; // 0=underflow（页首）, 1=overflow（页尾）
  bool matched = false;
};

enum class HeapBackend {
  QuickSafeRuntime,
  MteTagging,
};

struct TargetIndex {
  std::unordered_map<unsigned, std::vector<Target *>> heap_by_line;
  std::unordered_map<unsigned, std::vector<Target *>> stack_by_line;
  std::vector<Target *> stack_by_size;
};

struct MatchedCall {
  CallBase *call = nullptr;
  Target *target = nullptr;
};

struct MatchedAlloca {
  AllocaInst *alloca = nullptr;
  Target *target = nullptr;
};

struct ClonedFunction {
  Function *function = nullptr;
  std::vector<CallBase *> malloc_calls;
  std::vector<CallBase *> posix_memalign_calls;
};

std::string config_path() {
  const char *env = std::getenv("QS_TARGET_CONFIG");
  return env ? env : "config/targets.json";
}

std::string log_path() {
  const char *env = std::getenv("QS_PASS_LOG");
  return env ? env : "logs/pass.log";
}

std::string glibc_build_path() {
  return "/home/jdlu.guest/huawei2026/quickSafe_mte/build";
}

void log_event(const std::string &message) {
  std::ofstream out(log_path(), std::ios::app);
  out << "[pass] " << message << "\n";
  errs() << "[pass] " << message << "\n";
}

bool file_exists(const std::string &path) {
  std::ifstream in(path);
  return in.good();
}

void require_glibc_build() {
  std::string build = glibc_build_path();
  if (!file_exists(build + "/libc.so")) {
    std::string message =
        "QuickSafe mte-tagging backend missing libc.so in " + build;
    report_fatal_error(StringRef(message));
  }
  if (!file_exists(build + "/elf/ld-linux-aarch64.so.1") &&
      !file_exists(build + "/elf/ld.so")) {
    std::string message =
        "QuickSafe mte-tagging backend missing dynamic loader in " +
        build;
    report_fatal_error(StringRef(message));
  }
  log_event("glibc build checked path=" + build);
}

HeapBackend heap_backend(const Target &target) {
  if (target.backend.empty() || target.backend == "guard-page") {
    return HeapBackend::QuickSafeRuntime;
  }
  if (target.backend == "mte-tagging") {
    return HeapBackend::MteTagging;
  }
  std::string message = "QuickSafe unknown backend: " + target.backend;
  report_fatal_error(StringRef(message));
}

std::string heap_backend_name(HeapBackend backend) {
  switch (backend) {
  case HeapBackend::MteTagging:
    return "mte-tagging";
  case HeapBackend::QuickSafeRuntime:
    return "guard-page";
  }
  return "unknown";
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
  std::regex backend_re("\"backend\"\\s*:\\s*\"([^\"]+)\"");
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
    if (std::regex_search(obj, match, backend_re)) {
      target.backend = match[1];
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

TargetIndex build_target_index(std::vector<Target> &targets) {
  TargetIndex index;
  for (Target &target : targets) {
    if (target.kind == "heap") {
      index.heap_by_line[target.line].push_back(&target);
    } else if (target.kind == "stack") {
      if (target.line != 0) {
        index.stack_by_line[target.line].push_back(&target);
      }
      if (target.bytes != 0) {
        index.stack_by_size.push_back(&target);
      }
    }
  }
  return index;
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
  if (actual == expected || actual.ends_with(expected)) {
    return true;
  }
  return false;
}

bool debug_loc_matches_file(const DebugLoc &loc, StringRef expected) {
  if (!loc) {
    return false;
  }
  auto *scope = cast<DIScope>(loc.getScope());
  StringRef file = scope->getFilename();
  if (file_matches(file, expected)) {
    return true;
  }
  StringRef dir = scope->getDirectory();
  if (!dir.empty() && file.find('/') == StringRef::npos) {
    SmallString<256> full_path(dir);
    sys::path::append(full_path, file);
    return file_matches(full_path, expected);
  }
  return false;
}

Target *find_target_in_index(TargetIndex &index, const DebugLoc &loc,
                             StringRef kind) {
  if (!loc) {
    return nullptr;
  }

  std::unordered_map<unsigned, std::vector<Target *>> *by_line = nullptr;
  if (kind == "heap") {
    by_line = &index.heap_by_line;
  } else if (kind == "stack") {
    by_line = &index.stack_by_line;
  } else {
    return nullptr;
  }

  for (DebugLoc current = loc; current; current = current.getInlinedAt()) {
    auto targets = by_line->find(current.getLine());
    if (targets == by_line->end()) {
      continue;
    }
    for (Target *target : targets->second) {
      if (debug_loc_matches_file(current, target->file)) {
        return target;
      }
    }
  }
  return nullptr;
}

bool is_malloc_call(CallBase &call) {
  Function *callee = call.getCalledFunction();
  return callee && callee->getName() == "malloc";
}

bool is_posix_memalign_call(CallBase &call) {
  Function *callee = call.getCalledFunction();
  return callee && callee->getName() == "posix_memalign" &&
         call.arg_size() >= 3;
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

bool is_realloc_call(CallBase &call) {
  Function *callee = call.getCalledFunction();
  return callee && callee->getName() == "realloc";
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

Target *find_stack_target(TargetIndex &index, AllocaInst &alloca,
                          uint64_t bytes) {
  if (Target *target = find_target_in_index(index, alloca.getDebugLoc(), "stack")) {
    return target;
  }
  std::string file = function_file(*alloca.getFunction());
  for (Target *target : index.stack_by_size) {
    if (target->bytes == bytes && file_matches(file, target->file)) {
      return target;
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

ClonedFunction clone_function_for_target(Module &module, Function &callee,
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

  ClonedFunction result;
  result.function = clone;
  for (Instruction &instruction : instructions(callee)) {
    auto *call = dyn_cast<CallBase>(&instruction);
    if (!call || (!is_malloc_call(*call) && !is_posix_memalign_call(*call))) {
      continue;
    }
    auto mapped = value_map.find(call);
    if (mapped == value_map.end()) {
      continue;
    }
    if (auto *mapped_call = dyn_cast<CallBase>(mapped->second)) {
      if (is_malloc_call(*call)) {
        result.malloc_calls.push_back(mapped_call);
      } else {
        result.posix_memalign_calls.push_back(mapped_call);
      }
    }
  }
  return result;
}

CallInst *create_heap_replacement(IRBuilder<> &builder,
                                  FunctionCallee quicksafe_malloc,
                                  FunctionCallee mte_malloc,
                                  Type *size_ty, LLVMContext &ctx,
                                  Value *raw_size, HeapBackend backend,
                                  int mode) {
  Value *size = raw_size;
  if (size->getType() != size_ty) {
    size = builder.CreateZExtOrTrunc(size, size_ty);
  }
  if (backend == HeapBackend::MteTagging) {
    return builder.CreateCall(mte_malloc, {size});
  }

  Value *mode_val = ConstantInt::get(Type::getInt32Ty(ctx), mode);
  return builder.CreateCall(quicksafe_malloc, {size, mode_val});
}

unsigned rewrite_mallocs_in_clone(ArrayRef<CallBase *> malloc_calls,
                                  FunctionCallee guard_malloc,
                                  FunctionCallee mte_malloc,
                                  Type *size_ty, LLVMContext &ctx,
                                  HeapBackend backend, int mode) {
  for (CallBase *call : malloc_calls) {
    IRBuilder<> builder(call);
    CallInst *replacement =
	        create_heap_replacement(builder, guard_malloc, mte_malloc,
                                size_ty, ctx, call->getArgOperand(0), backend,
                                mode);
    replacement->setDebugLoc(call->getDebugLoc());
    call->replaceAllUsesWith(replacement);
    call->eraseFromParent();
  }

  return static_cast<unsigned>(malloc_calls.size());
}

void rewrite_posix_memalign_call(CallBase *call, FunctionCallee guard_malloc,
                                 FunctionCallee mte_malloc,
                                 Type *size_ty, LLVMContext &ctx,
                                 HeapBackend backend, int mode) {
  IRBuilder<> builder(call);
  CallInst *replacement =
      create_heap_replacement(builder, guard_malloc, mte_malloc,
                              size_ty, ctx, call->getArgOperand(2), backend,
                              mode);
  replacement->setDebugLoc(call->getDebugLoc());
  builder.CreateStore(replacement, call->getArgOperand(0));

  if (!call->use_empty()) {
    Value *is_null =
        builder.CreateICmpEQ(replacement, ConstantPointerNull::get(
                                              PointerType::getUnqual(ctx)));
    Value *success = ConstantInt::get(call->getType(), 0);
    Value *enomem = ConstantInt::get(call->getType(), 12);
    Value *status = builder.CreateSelect(is_null, enomem, success);
    call->replaceAllUsesWith(status);
  }
  call->eraseFromParent();
}

unsigned rewrite_posix_memaligns_in_clone(ArrayRef<CallBase *> calls,
                                          FunctionCallee guard_malloc,
                                          FunctionCallee mte_malloc,
                                          Type *size_ty, LLVMContext &ctx,
                                          HeapBackend backend, int mode) {
  for (CallBase *call : calls) {
    rewrite_posix_memalign_call(call, guard_malloc, mte_malloc,
                                size_ty, ctx, backend, mode);
  }
  return static_cast<unsigned>(calls.size());
}

struct QuickSafePass : public PassInfoMixin<QuickSafePass> {
  PreservedAnalyses run(Module &module, ModuleAnalysisManager &) {
    bool changed = false;
    std::vector<Target> targets = load_targets();
    TargetIndex target_index = build_target_index(targets);
    LLVMContext &ctx = module.getContext();
    Type *size_ty = Type::getInt64Ty(ctx);
    PointerType *ptr_ty = PointerType::getUnqual(ctx);
    FunctionCallee isolated_malloc =
        module.getOrInsertFunction("qs_isolated_malloc_mode", ptr_ty, size_ty,
                                    Type::getInt32Ty(ctx));
    FunctionCallee guard_malloc =
        module.getOrInsertFunction("guard_malloc", ptr_ty, size_ty,
                                    Type::getInt32Ty(ctx));
    FunctionCallee mte_malloc =
        module.getOrInsertFunction("qs_mte_malloc", ptr_ty, size_ty);
    FunctionCallee guard_free =
        module.getOrInsertFunction("guard_free", Type::getVoidTy(ctx), ptr_ty);
    FunctionCallee qs_free =
        module.getOrInsertFunction("qs_free", Type::getVoidTy(ctx), ptr_ty);
    FunctionCallee qs_realloc =
        module.getOrInsertFunction("qs_realloc", ptr_ty, ptr_ty, size_ty);
    bool uses_mte_tagging = false;
    bool uses_quicksafe_heap = false;
    for (const Target &target : targets) {
      if (target.kind != "heap") {
        continue;
      }
      if (heap_backend(target) == HeapBackend::MteTagging) {
        uses_mte_tagging = true;
      } else {
        uses_quicksafe_heap = true;
      }
    }
    if (uses_mte_tagging) {
      require_glibc_build();
    }

    const DataLayout &dl = module.getDataLayout();
    std::vector<MatchedCall> heap_calls;
    std::vector<MatchedCall> heap_wrapper_calls;
    std::vector<CallBase *> free_calls;
    std::vector<CallBase *> realloc_calls;
    std::vector<MatchedAlloca> stack_allocas;
    std::unordered_map<Function *, std::vector<ReturnInst *>> returns_by_function;
    for (Function &function : module) {
      for (Instruction &instruction : instructions(function)) {
        if (auto *call = dyn_cast<CallBase>(&instruction)) {
          if (Target *target =
                  find_target_in_index(target_index, call->getDebugLoc(), "heap")) {
            if (is_malloc_call(*call)) {
              heap_calls.push_back({call, target});
            } else if (is_posix_memalign_call(*call)) {
              heap_calls.push_back({call, target});
            } else {
              heap_wrapper_calls.push_back({call, target});
            }
          }
          if (is_free_call(*call)) {
            free_calls.push_back(call);
          }
          if (is_realloc_call(*call)) {
            realloc_calls.push_back(call);
          }
        }
        if (auto *alloca = dyn_cast<AllocaInst>(&instruction)) {
          uint64_t bytes = alloca_size_bytes(dl, *alloca);
          if (Target *target = find_stack_target(target_index, *alloca, bytes)) {
            stack_allocas.push_back({alloca, target});
          }
        }
      }
    }

    for (MatchedCall &match : heap_calls) {
      CallBase *call = match.call;
      Target *target = match.target;
      IRBuilder<> builder(call);
      HeapBackend backend = heap_backend(*target);
      if (is_malloc_call(*call)) {
        CallInst *replacement = create_heap_replacement(
            builder, isolated_malloc, mte_malloc, size_ty, ctx,
            call->getArgOperand(0), backend, target->mode);
        replacement->setDebugLoc(call->getDebugLoc());
        call->replaceAllUsesWith(replacement);
        call->eraseFromParent();
      } else {
        rewrite_posix_memalign_call(call, isolated_malloc, mte_malloc,
                                    size_ty, ctx, backend, target->mode);
      }
      target->matched = true;
      log_event("rewrite heap name=" + target->name + " at " +
                target->file + ":" + std::to_string(target->line) +
                " backend=" + heap_backend_name(backend));
      changed = true;
    }

    for (MatchedCall &match : heap_wrapper_calls) {
      CallBase *call = match.call;
      Target *target = match.target;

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

      ClonedFunction clone = clone_function_for_target(module, *callee, *target);
      HeapBackend backend = heap_backend(*target);
      unsigned rewrites = rewrite_mallocs_in_clone(
          clone.malloc_calls, guard_malloc, mte_malloc, size_ty, ctx,
          backend, target->mode);
      unsigned posix_rewrites = rewrite_posix_memaligns_in_clone(
          clone.posix_memalign_calls, guard_malloc, mte_malloc,
          size_ty, ctx, backend, target->mode);
      if (rewrites == 0 && posix_rewrites == 0) {
        clone.function->eraseFromParent();
        log_event("clone skip name=" + target->name + " callee=" +
                  callee->getName().str() +
                  " reason=no-supported-allocator-in-callee at " +
                  location_string(call->getDebugLoc()));
        continue;
      }

      call->setCalledFunction(clone.function);
      target->matched = true;
      log_event("clone heap-wrapper name=" + target->name + " at " +
                target->file + ":" + std::to_string(target->line) +
                " callsite=" + location_string(call->getDebugLoc()) +
                " callee=" + callee->getName().str() +
                " clone=" + clone.function->getName().str() +
                " backend=" + heap_backend_name(backend) +
                " malloc-rewrites=" + std::to_string(rewrites) +
                " posix-memalign-rewrites=" +
                std::to_string(posix_rewrites));
      changed = true;
    }

    if (uses_quicksafe_heap) {
      for (CallBase *call : realloc_calls) {
        IRBuilder<> builder(call);
        Value *ptr = call->getArgOperand(0);
        Value *size = call->getArgOperand(1);
        if (size->getType() != size_ty) {
          size = builder.CreateIntCast(size, size_ty, false);
        }
        CallInst *replacement = builder.CreateCall(qs_realloc, {ptr, size});
        replacement->setDebugLoc(call->getDebugLoc());
        call->replaceAllUsesWith(replacement);
        call->eraseFromParent();
        log_event("rewrite realloc at " +
                  debug_file(replacement->getDebugLoc()) + ":" +
                  std::to_string(replacement->getDebugLoc()
                                     ? replacement->getDebugLoc().getLine()
                                     : 0));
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
                  ":" +
                  std::to_string(replacement->getDebugLoc()
                                     ? replacement->getDebugLoc().getLine()
                                     : 0));
        changed = true;
      }
    }

    for (MatchedAlloca &match : stack_allocas) {
      AllocaInst *alloca = match.alloca;
      uint64_t bytes = alloca_size_bytes(dl, *alloca);
      Target *target = match.target;
      IRBuilder<> builder(alloca);
      Value *size = ConstantInt::get(size_ty, bytes);
      Value *mode_val = ConstantInt::get(Type::getInt32Ty(ctx),
                                          target->mode);
      CallInst *replacement =
          builder.CreateCall(guard_malloc, {size, mode_val});
      replacement->setDebugLoc(alloca->getDebugLoc());
      alloca->replaceAllUsesWith(replacement);

      Function *function = alloca->getFunction();
      auto returns_it = returns_by_function.find(function);
      if (returns_it == returns_by_function.end()) {
        std::vector<ReturnInst *> returns;
        for (BasicBlock &bb : *function) {
          if (auto *ret = dyn_cast<ReturnInst>(bb.getTerminator())) {
            returns.push_back(ret);
          }
        }
        returns_it = returns_by_function.emplace(function, std::move(returns)).first;
      }
      for (ReturnInst *ret : returns_it->second) {
        IRBuilder<> free_builder(ret);
        free_builder.CreateCall(guard_free, {replacement});
      }
      if (alloca->use_empty()) {
        alloca->eraseFromParent();
      }
      target->matched = true;
      log_event("rewrite stack name=" + target->name + " bytes=" +
                std::to_string(bytes) + " at " + target->file + ":" +
                std::to_string(target->line));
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
  return {LLVM_PLUGIN_API_VERSION, QUICKSAFE_PLUGIN_NAME, LLVM_VERSION_STRING,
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
