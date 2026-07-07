ROOT ?= ..
BUILD ?= $(ROOT)/build
PASS_SO ?= $(BUILD)/QuickSafePass.so
RUNTIME_LIB ?= $(BUILD)/libqs_runtime.a
CONFIG ?= $(BUILD)/example.json
LLVM_BINDIR ?=

CC := $(if $(LLVM_BINDIR),$(LLVM_BINDIR)/clang,clang)
LLVM_CC := $(if $(LLVM_BINDIR),$(LLVM_BINDIR)/clang,clang)
LLVM_CXX := $(if $(LLVM_BINDIR),$(LLVM_BINDIR)/clang++,clang++)
LLVM_LINK := $(if $(LLVM_BINDIR),$(LLVM_BINDIR)/llvm-link,llvm-link)
LLVM_OPT := $(if $(LLVM_BINDIR),$(LLVM_BINDIR)/opt,opt)
CFLAGS ?= -g -O0
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
CXX_RUNTIME_LIBS := -lc++ -lpthread
else
CXX_RUNTIME_LIBS := -lstdc++ -lpthread
endif

TEST_BIN ?= test_hardened
LTO_TEST_BIN ?= test_hardened_lto
GLIBC_ISOLATE_TEST_BIN ?= test_glibc_isolate_lto
REALLOC_TEST_BIN ?= realloc_hardened_lto
CLONE_TEST_BIN ?= clone_hardened_lto
CLONE_POSIX_TEST_BIN ?= clone_posix_hardened_lto
INLINE_POSIX_TEST_BIN ?= inline_posix_hardened_lto
PASS_LOG ?= test_pass.log
RUN_LOG ?= test_run.log
TS := $(shell date +%Y%m%d_%H%M%S)
LTO_PASS_LOG ?= test_lto_pass_$(TS).log
LTO_RUN_LOG ?= test_lto_run_$(TS).log
GLIBC_BUILD ?= /home/jdlu.guest/huawei2026/quickSafe_mte/build
GLIBC_LD := $(GLIBC_BUILD)/elf/ld-linux-aarch64.so.1
GLIBC_LIBPATH := $(GLIBC_BUILD):$(GLIBC_BUILD)/nptl:$(GLIBC_BUILD)/math:$(GLIBC_BUILD)/dlfcn:$(GLIBC_BUILD)/rt
GLIBC_ISOLATE_CONFIG ?= glibc_isolate_target.json
GLIBC_ISOLATE_PASS_LOG ?= test_glibc_isolate_lto_pass_$(TS).log
REALLOC_CONFIG ?= realloc_target.json
REALLOC_PASS_LOG ?= test_realloc_lto_pass_$(TS).log
REALLOC_RUN_LOG ?= test_realloc_lto_run_$(TS).log
CLONE_CONFIG ?= clone_target.json
CLONE_PASS_LOG ?= test_clone_lto_pass_$(TS).log
CLONE_RUN_LOG ?= test_clone_lto_run_$(TS).log
CLONE_POSIX_CONFIG ?= clone_posix_target.json
CLONE_POSIX_PASS_LOG ?= test_clone_posix_lto_pass_$(TS).log
CLONE_POSIX_RUN_LOG ?= test_clone_posix_lto_run_$(TS).log
INLINE_POSIX_CONFIG ?= inline_posix_target.json
INLINE_POSIX_PASS_LOG ?= test_inline_posix_lto_pass_$(TS).log
INLINE_POSIX_RUN_LOG ?= test_inline_posix_lto_run_$(TS).log

.PHONY: all lto glibc-isolate-lto realloc-lto clone-lto clone-posix-lto inline-posix-lto run run-lto run-glibc-isolate-lto run-realloc-lto run-clone-lto run-clone-posix-lto run-inline-posix-lto clean FORCE

# 构建测试程序：用 Pass 插件编译 test.c，链接 Runtime 静态库
all: $(TEST_BIN)
	@echo ""
	@echo "[test] 测试程序构建完成: $(TEST_BIN)"
	@echo "[test] Pass 日志: $(PASS_LOG)"

$(TEST_BIN): test.c $(PASS_SO) $(RUNTIME_LIB) $(CONFIG)
	@echo "[test] 编译 test.c（注入 Pass 插件 + 链接 Runtime 库）"
	QS_TARGET_CONFIG=$(CONFIG) QS_PASS_LOG=$(PASS_LOG) \
	  $(CC) $(CFLAGS) -fpass-plugin=$(PASS_SO) -Xclang -disable-O0-optnone \
	  -c test.c -o $(BUILD)/test.o
	$(LLVM_CXX) $(BUILD)/test.o -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS)

# 构建 LTO 测试程序：编译为 LLVM bitcode，在 Full LTO 链接阶段加载 Pass 插件
# 本地验证路径使用 llvm-link + opt 模拟链接后整模块 IR 阶段，避免依赖系统是否安装 lld。
lto: $(LTO_TEST_BIN)
	@echo ""
	@echo "[test] LTO 测试程序构建完成: $(LTO_TEST_BIN)"
	@echo "[test] LTO Pass 日志: $(LTO_PASS_LOG)"

glibc-isolate-lto: $(GLIBC_ISOLATE_TEST_BIN)
	@echo ""
	@echo "[test] glibc isolate LTO 测试程序构建完成: $(GLIBC_ISOLATE_TEST_BIN)"
	@echo "[test] glibc isolate LTO Pass 日志: $(GLIBC_ISOLATE_PASS_LOG)"

realloc-lto: $(REALLOC_TEST_BIN)
	@echo ""
	@echo "[test] realloc LTO 测试程序构建完成: $(REALLOC_TEST_BIN)"
	@echo "[test] realloc LTO Pass 日志: $(REALLOC_PASS_LOG)"

clone-lto: $(CLONE_TEST_BIN)
	@echo ""
	@echo "[test] clone LTO 测试程序构建完成: $(CLONE_TEST_BIN)"
	@echo "[test] clone LTO Pass 日志: $(CLONE_PASS_LOG)"

clone-posix-lto: $(CLONE_POSIX_TEST_BIN)
	@echo ""
	@echo "[test] clone posix_memalign LTO 测试程序构建完成: $(CLONE_POSIX_TEST_BIN)"
	@echo "[test] clone posix_memalign LTO Pass 日志: $(CLONE_POSIX_PASS_LOG)"

inline-posix-lto: $(INLINE_POSIX_TEST_BIN)
	@echo ""
	@echo "[test] inline posix_memalign LTO 测试程序构建完成: $(INLINE_POSIX_TEST_BIN)"
	@echo "[test] inline posix_memalign LTO Pass 日志: $(INLINE_POSIX_PASS_LOG)"

$(LTO_TEST_BIN): test.c $(PASS_SO) $(RUNTIME_LIB) $(CONFIG) FORCE
	@echo "[test] 编译 test.c（生成 LTO bitcode，链接后整模块运行 Pass，链接 Runtime 库）"
	$(LLVM_CC) $(CFLAGS) -flto=full -emit-llvm -c test.c -o $(BUILD)/test_lto.bc
	$(LLVM_LINK) $(BUILD)/test_lto.bc -o $(BUILD)/test_lto_linked.bc
	QS_TARGET_CONFIG=$(CONFIG) QS_PASS_LOG=$(LTO_PASS_LOG) \
	  $(LLVM_OPT) -load-pass-plugin=$(PASS_SO) -passes=quick-safe-pass \
	  $(BUILD)/test_lto_linked.bc -o $(BUILD)/test_lto_hardened.bc
	$(LLVM_CC) -c $(BUILD)/test_lto_hardened.bc -o $(BUILD)/test_lto_hardened.o
	$(LLVM_CXX) $(BUILD)/test_lto_hardened.o -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS)

$(GLIBC_ISOLATE_TEST_BIN): test.c $(PASS_SO) $(RUNTIME_LIB) $(GLIBC_ISOLATE_CONFIG) FORCE
	@echo "[test] 编译 test.c（LD 阶段 LTO 加载 Pass，目标 heap malloc 替换为 qs_mte_malloc）"
	QS_TARGET_CONFIG=$(GLIBC_ISOLATE_CONFIG) QS_PASS_LOG=$(GLIBC_ISOLATE_PASS_LOG) \
	  $(LLVM_CC) $(CFLAGS) -flto -fuse-ld=lld \
	  -Wl,--load-pass-plugin=$(PASS_SO) \
	  -Wl,--dynamic-linker=$(GLIBC_LD) -Wl,-rpath,$(GLIBC_BUILD) \
	  -Wl,-rpath-link,$(GLIBC_LIBPATH) -L$(GLIBC_BUILD) \
	  test.c -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS) \
	  -Wl,--start-group $(GLIBC_BUILD)/libc.so $(GLIBC_BUILD)/libc_nonshared.a \
	  -Wl,--as-needed $(GLIBC_BUILD)/elf/ld.so -Wl,--no-as-needed \
		  -Wl,--end-group

$(REALLOC_TEST_BIN): realloc_test.c $(PASS_SO) $(RUNTIME_LIB) $(REALLOC_CONFIG) FORCE
	@echo "[test] 编译 realloc_test.c（验证 isolated pointer 的 realloc/free 生命周期）"
	$(LLVM_CC) $(CFLAGS) -flto=full -emit-llvm -c realloc_test.c -o $(BUILD)/realloc_lto.bc
	$(LLVM_LINK) $(BUILD)/realloc_lto.bc -o $(BUILD)/realloc_lto_linked.bc
	QS_TARGET_CONFIG=$(REALLOC_CONFIG) QS_PASS_LOG=$(REALLOC_PASS_LOG) \
	  $(LLVM_OPT) -load-pass-plugin=$(PASS_SO) -passes=quick-safe-pass \
	  $(BUILD)/realloc_lto_linked.bc -o $(BUILD)/realloc_lto_hardened.bc
	$(LLVM_CC) -c $(BUILD)/realloc_lto_hardened.bc -o $(BUILD)/realloc_lto_hardened.o
	$(LLVM_CXX) $(BUILD)/realloc_lto_hardened.o -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS)

$(CLONE_TEST_BIN): clone_test.c $(PASS_SO) $(RUNTIME_LIB) $(CLONE_CONFIG) FORCE
	@echo "[test] 编译 clone_test.c（验证 wrapper clone 后只加固目标调用点）"
	$(LLVM_CC) $(CFLAGS) -flto=full -emit-llvm -c clone_test.c -o $(BUILD)/clone_lto.bc
	$(LLVM_LINK) $(BUILD)/clone_lto.bc -o $(BUILD)/clone_lto_linked.bc
	QS_TARGET_CONFIG=$(CLONE_CONFIG) QS_PASS_LOG=$(CLONE_PASS_LOG) \
	  $(LLVM_OPT) -load-pass-plugin=$(PASS_SO) -passes=quick-safe-pass \
	  $(BUILD)/clone_lto_linked.bc -o $(BUILD)/clone_lto_hardened.bc
	$(LLVM_CC) -c $(BUILD)/clone_lto_hardened.bc -o $(BUILD)/clone_lto_hardened.o
	$(LLVM_CXX) $(BUILD)/clone_lto_hardened.o -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS)

$(CLONE_POSIX_TEST_BIN): clone_posix_test.c $(PASS_SO) $(RUNTIME_LIB) $(CLONE_POSIX_CONFIG) FORCE
	@echo "[test] 编译 clone_posix_test.c（验证 wrapper clone 后改写 posix_memalign）"
	$(LLVM_CC) $(CFLAGS) -flto=full -emit-llvm -c clone_posix_test.c -o $(BUILD)/clone_posix_lto.bc
	$(LLVM_LINK) $(BUILD)/clone_posix_lto.bc -o $(BUILD)/clone_posix_lto_linked.bc
	QS_TARGET_CONFIG=$(CLONE_POSIX_CONFIG) QS_PASS_LOG=$(CLONE_POSIX_PASS_LOG) \
	  $(LLVM_OPT) -load-pass-plugin=$(PASS_SO) -passes=quick-safe-pass \
	  $(BUILD)/clone_posix_lto_linked.bc -o $(BUILD)/clone_posix_lto_hardened.bc
	$(LLVM_CC) -c $(BUILD)/clone_posix_lto_hardened.bc -o $(BUILD)/clone_posix_lto_hardened.o
	$(LLVM_CXX) $(BUILD)/clone_posix_lto_hardened.o -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS)

$(INLINE_POSIX_TEST_BIN): inline_posix_test.c $(PASS_SO) $(RUNTIME_LIB) $(INLINE_POSIX_CONFIG) FORCE
	@echo "[test] 编译 inline_posix_test.c（验证 inlinedAt 调用点匹配 posix_memalign）"
	$(LLVM_CC) -g -O1 -flto=full -emit-llvm -c inline_posix_test.c -o $(BUILD)/inline_posix_lto.bc
	$(LLVM_LINK) $(BUILD)/inline_posix_lto.bc -o $(BUILD)/inline_posix_lto_linked.bc
	QS_TARGET_CONFIG=$(INLINE_POSIX_CONFIG) QS_PASS_LOG=$(INLINE_POSIX_PASS_LOG) \
	  $(LLVM_OPT) -load-pass-plugin=$(PASS_SO) -passes=quick-safe-pass \
	  $(BUILD)/inline_posix_lto_linked.bc -o $(BUILD)/inline_posix_lto_hardened.bc
	$(LLVM_CC) -c $(BUILD)/inline_posix_lto_hardened.bc -o $(BUILD)/inline_posix_lto_hardened.o
	$(LLVM_CXX) $(BUILD)/inline_posix_lto_hardened.o -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS)

# 运行测试程序并校验结果
run: $(TEST_BIN)
	@echo "[test] 运行测试程序: ./$(TEST_BIN)"
	@./$(TEST_BIN) > $(RUN_LOG) 2>&1; exit_code=$$?; \
	  cat $(RUN_LOG); \
	  if [ $$exit_code -ne 0 ]; then \
	    echo "[test] 失败: 退出码 $$exit_code"; exit 1; \
	  fi; \
	  echo "[test] 运行日志已保存: $(RUN_LOG)"
	@echo ""
	@echo "[test] 校验 Pass 重写日志: $(PASS_LOG)"
	@if grep -q "rewrite heap" $(PASS_LOG) && grep -q "rewrite stack" $(PASS_LOG) && grep -q "rewrite free" $(PASS_LOG); then \
	  echo "[test] Pass 重写校验通过（heap + stack + free 均已重写）"; \
	else \
	  echo "[test] 失败: Pass 重写日志不完整"; \
	  grep -E "rewrite|target-not-matched" $(PASS_LOG) || true; \
	  exit 1; \
	fi
	@echo ""
	@echo "[test] 全部测试通过"

# 运行 LTO 测试程序并校验结果
run-lto: $(LTO_TEST_BIN)
	@echo "[test] 运行 LTO 测试程序: ./$(LTO_TEST_BIN)"
	@./$(LTO_TEST_BIN) > $(LTO_RUN_LOG) 2>&1; exit_code=$$?; \
	  cat $(LTO_RUN_LOG); \
	  if [ $$exit_code -ne 0 ]; then \
	    echo "[test] 失败: 退出码 $$exit_code"; exit 1; \
	  fi; \
	  echo "[test] LTO 运行日志已保存: $(LTO_RUN_LOG)"
	@echo ""
	@echo "[test] 校验 LTO Pass 重写日志: $(LTO_PASS_LOG)"
	@if grep -q "rewrite heap" $(LTO_PASS_LOG) && grep -q "rewrite stack" $(LTO_PASS_LOG) && grep -q "rewrite free" $(LTO_PASS_LOG); then \
	  echo "[test] LTO Pass 重写校验通过（heap + stack + free 均已重写）"; \
	else \
	  echo "[test] 失败: LTO Pass 重写日志不完整"; \
	  grep -E "rewrite|target-not-matched" $(LTO_PASS_LOG) || true; \
	  exit 1; \
	fi
	@echo ""
	@echo "[test] LTO 全部测试通过"

run-glibc-isolate-lto: $(GLIBC_ISOLATE_TEST_BIN)
	@echo "[test] 校验 glibc isolate LTO Pass 重写日志: $(GLIBC_ISOLATE_PASS_LOG)"
	@if grep -q "rewrite heap.*backend=mte-tagging" $(GLIBC_ISOLATE_PASS_LOG); then \
	  echo "[test] Pass 日志包含 mte-tagging heap 重写"; \
	else \
	  echo "[test] 失败: Pass 日志缺少 mte-tagging heap 重写"; \
	  grep -E "rewrite|target-not-matched|backend" $(GLIBC_ISOLATE_PASS_LOG) || true; \
	  exit 1; \
	fi
	@echo "[test] 校验二进制符号引用 qs_mte_malloc 和 isolate_malloc"
	@if nm $(GLIBC_ISOLATE_TEST_BIN) | grep -q " T qs_mte_malloc" && nm -D $(GLIBC_ISOLATE_TEST_BIN) | grep -Eq " [Uw] isolate_malloc"; then \
	  echo "[test] qs_mte_malloc wrapper 与 isolate_malloc 动态引用校验通过"; \
	else \
	  echo "[test] 失败: 未找到 qs_mte_malloc wrapper 或 isolate_malloc 动态引用"; \
	  nm $(GLIBC_ISOLATE_TEST_BIN) | grep -E "qs_mte_malloc|qs_mte_free|isolate_malloc|qs_isolated|guard_malloc" || true; \
	  nm -D $(GLIBC_ISOLATE_TEST_BIN) | grep -E "qs_mte_malloc|qs_mte_free|isolate_malloc|qs_isolated|guard_malloc" || true; \
	  exit 1; \
	fi

run-realloc-lto: $(REALLOC_TEST_BIN)
	@echo "[test] 运行 realloc LTO 测试程序: ./$(REALLOC_TEST_BIN)"
	@./$(REALLOC_TEST_BIN) > $(REALLOC_RUN_LOG) 2>&1; exit_code=$$?; \
	  cat $(REALLOC_RUN_LOG); \
	  if [ $$exit_code -ne 0 ]; then \
	    echo "[test] 失败: 退出码 $$exit_code"; exit 1; \
	  fi; \
	  echo "[test] realloc LTO 运行日志已保存: $(REALLOC_RUN_LOG)"
	@echo "[test] 校验 realloc Pass 重写日志: $(REALLOC_PASS_LOG)"
	@if grep -q "rewrite heap" $(REALLOC_PASS_LOG) && grep -q "rewrite realloc" $(REALLOC_PASS_LOG) && grep -q "rewrite free" $(REALLOC_PASS_LOG); then \
	  echo "[test] realloc Pass 重写校验通过（heap + realloc + free 均已重写）"; \
	else \
	  echo "[test] 失败: realloc Pass 重写日志不完整"; \
		  grep -E "rewrite|target-not-matched" $(REALLOC_PASS_LOG) || true; \
		  exit 1; \
		fi

run-clone-lto: $(CLONE_TEST_BIN)
	@echo "[test] 运行 clone LTO 测试程序: ./$(CLONE_TEST_BIN)"
	@./$(CLONE_TEST_BIN) > $(CLONE_RUN_LOG) 2>&1; exit_code=$$?; \
	  cat $(CLONE_RUN_LOG); \
	  if [ $$exit_code -eq 0 ]; then \
	    echo "[test] 失败: clone 测试应触发 guard page 非 0 退出"; exit 1; \
	  fi; \
	  echo "[test] clone LTO 运行日志已保存: $(CLONE_RUN_LOG)"; \
	  echo "[test] clone 测试按预期触发保护: 退出码 $$exit_code"
	@echo "[test] 校验 clone Pass 重写日志: $(CLONE_PASS_LOG)"
	@if grep -q "clone heap-wrapper.*target_project_malloc" $(CLONE_PASS_LOG) && grep -q "malloc-rewrites=1" $(CLONE_PASS_LOG); then \
	  echo "[test] clone Pass 重写校验通过（wrapper clone + 目标 heap 重写）"; \
	else \
	  echo "[test] 失败: clone Pass 重写日志不完整"; \
	  grep -E "clone|rewrite|target-not-matched" $(CLONE_PASS_LOG) || true; \
	  exit 1; \
	fi

run-clone-posix-lto: $(CLONE_POSIX_TEST_BIN)
	@echo "[test] 运行 clone posix_memalign LTO 测试程序: ./$(CLONE_POSIX_TEST_BIN)"
	@./$(CLONE_POSIX_TEST_BIN) > $(CLONE_POSIX_RUN_LOG) 2>&1; exit_code=$$?; \
	  cat $(CLONE_POSIX_RUN_LOG); \
	  if [ $$exit_code -eq 0 ]; then \
	    echo "[test] 失败: clone posix_memalign 测试应触发 guard page 非 0 退出"; exit 1; \
	  fi; \
	  echo "[test] clone posix_memalign LTO 运行日志已保存: $(CLONE_POSIX_RUN_LOG)"; \
	  echo "[test] clone posix_memalign 测试按预期触发保护: 退出码 $$exit_code"
	@echo "[test] 校验 clone posix_memalign Pass 重写日志: $(CLONE_POSIX_PASS_LOG)"
	@if grep -q "clone heap-wrapper.*target_project_aligned_malloc" $(CLONE_POSIX_PASS_LOG) && grep -q "posix-memalign-rewrites=1" $(CLONE_POSIX_PASS_LOG); then \
	  echo "[test] clone posix_memalign Pass 重写校验通过（wrapper clone + 目标 posix_memalign 重写）"; \
	else \
	  echo "[test] 失败: clone posix_memalign Pass 重写日志不完整"; \
	  grep -E "clone|rewrite|target-not-matched|posix" $(CLONE_POSIX_PASS_LOG) || true; \
	  exit 1; \
	fi

run-inline-posix-lto: $(INLINE_POSIX_TEST_BIN)
	@echo "[test] 运行 inline posix_memalign LTO 测试程序: ./$(INLINE_POSIX_TEST_BIN)"
	@./$(INLINE_POSIX_TEST_BIN) > $(INLINE_POSIX_RUN_LOG) 2>&1; exit_code=$$?; \
	  cat $(INLINE_POSIX_RUN_LOG); \
	  if [ $$exit_code -eq 0 ]; then \
	    echo "[test] 失败: inline posix_memalign 测试应触发 guard page 非 0 退出"; exit 1; \
	  fi; \
	  echo "[test] inline posix_memalign LTO 运行日志已保存: $(INLINE_POSIX_RUN_LOG)"; \
	  echo "[test] inline posix_memalign 测试按预期触发保护: 退出码 $$exit_code"
	@echo "[test] 校验 inline posix_memalign Pass 重写日志: $(INLINE_POSIX_PASS_LOG)"
	@if grep -q "rewrite heap.*target_inline_aligned_malloc" $(INLINE_POSIX_PASS_LOG); then \
	  echo "[test] inline posix_memalign Pass 重写校验通过（inlinedAt 调用点 + posix_memalign 重写）"; \
	else \
	  echo "[test] 失败: inline posix_memalign Pass 重写日志不完整"; \
	  grep -E "rewrite|target-not-matched|posix" $(INLINE_POSIX_PASS_LOG) || true; \
	  exit 1; \
	fi

# 清理测试产物
clean:
	@echo "[test] 清理测试产物"
	rm -f $(TEST_BIN) $(LTO_TEST_BIN) $(GLIBC_ISOLATE_TEST_BIN) $(REALLOC_TEST_BIN) $(CLONE_TEST_BIN) $(CLONE_POSIX_TEST_BIN) $(INLINE_POSIX_TEST_BIN) $(PASS_LOG) $(RUN_LOG) test_lto_pass_*.log test_lto_run_*.log test_glibc_isolate_lto_pass_*.log test_realloc_lto_pass_*.log test_realloc_lto_run_*.log test_clone_lto_pass_*.log test_clone_lto_run_*.log test_clone_posix_lto_pass_*.log test_clone_posix_lto_run_*.log test_inline_posix_lto_pass_*.log test_inline_posix_lto_run_*.log

FORCE:
