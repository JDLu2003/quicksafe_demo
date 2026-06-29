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
PASS_LOG ?= test_pass.log
RUN_LOG ?= test_run.log
TS := $(shell date +%Y%m%d_%H%M%S)
LTO_PASS_LOG ?= test_lto_pass_$(TS).log
LTO_RUN_LOG ?= test_lto_run_$(TS).log

.PHONY: all lto run run-lto clean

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

$(LTO_TEST_BIN): test.c $(PASS_SO) $(RUNTIME_LIB) $(CONFIG)
	@echo "[test] 编译 test.c（生成 LTO bitcode，链接后整模块运行 Pass，链接 Runtime 库）"
	$(LLVM_CC) $(CFLAGS) -flto=full -emit-llvm -c test.c -o $(BUILD)/test_lto.bc
	$(LLVM_LINK) $(BUILD)/test_lto.bc -o $(BUILD)/test_lto_linked.bc
	QS_TARGET_CONFIG=$(CONFIG) QS_PASS_LOG=$(LTO_PASS_LOG) \
	  $(LLVM_OPT) -load-pass-plugin=$(PASS_SO) -passes=quick-safe-pass \
	  $(BUILD)/test_lto_linked.bc -o $(BUILD)/test_lto_hardened.bc
	$(LLVM_CC) -c $(BUILD)/test_lto_hardened.bc -o $(BUILD)/test_lto_hardened.o
	$(LLVM_CXX) $(BUILD)/test_lto_hardened.o -o $@ $(RUNTIME_LIB) $(CXX_RUNTIME_LIBS)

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

# 清理测试产物
clean:
	@echo "[test] 清理测试产物"
	rm -f $(TEST_BIN) $(LTO_TEST_BIN) $(PASS_LOG) $(RUN_LOG) test_lto_pass_*.log test_lto_run_*.log
