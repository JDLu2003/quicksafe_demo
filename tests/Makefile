ROOT ?= ..
BUILD ?= $(ROOT)/build
PASS_SO ?= $(BUILD)/QuickSafePass.so
RUNTIME_LIB ?= $(BUILD)/libqs_runtime.a
CONFIG ?= $(BUILD)/example.json

CC := clang
CFLAGS ?= -g -O0

TEST_BIN ?= test_hardened
PASS_LOG ?= test_pass.log
RUN_LOG ?= test_run.log

.PHONY: all run clean

# 构建测试程序：用 Pass 插件编译 test.c，链接 Runtime 静态库
all: $(TEST_BIN)
	@echo ""
	@echo "[test] 测试程序构建完成: $(TEST_BIN)"
	@echo "[test] Pass 日志: $(PASS_LOG)"

$(TEST_BIN): test.c $(PASS_SO) $(RUNTIME_LIB) $(CONFIG)
	@echo "[test] 编译 test.c（注入 Pass 插件 + 链接 Runtime 库）"
	QS_TARGET_CONFIG=$(CONFIG) QS_PASS_LOG=$(PASS_LOG) \
	  $(CC) $(CFLAGS) -fpass-plugin=$(PASS_SO) -Xclang -disable-O0-optnone \
	  test.c -o $@ $(RUNTIME_LIB) -lstdc++ -lpthread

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

# 清理测试产物
clean:
	@echo "[test] 清理测试产物"
	rm -f $(TEST_BIN) $(PASS_LOG) $(RUN_LOG)
