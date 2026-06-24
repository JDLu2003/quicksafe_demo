ROOT := $(CURDIR)
BUILD := $(ROOT)/build
CXX ?= clang++
LLVM_CONFIG ?= llvm-config
DEMO_DIR := $(ROOT)/demo/quickSafe

# 生成物路径（精细化登记，不使用通配符）
PASS_SO           := $(BUILD)/QuickSafePass.so
RUNTIME_OBJ       := $(BUILD)/qs_runtime.o
RUNTIME_LIB       := $(BUILD)/libqs_runtime.a
SMOKE_BIN         := $(BUILD)/runtime_smoke
TEST_BIN          := $(BUILD)/runtime_test
BASELINE_BIN      := $(BUILD)/baseline_demo
HARDENED_BIN      := $(BUILD)/hardened_demo
BASELINE_SUBDIR   := $(BUILD)/quickSafe-baseline
HARDENED_SUBDIR   := $(BUILD)/quickSafe-hardened
VULC_HEAP_SUBDIR  := $(BUILD)/vulnerability_demo_c-hardened
VULC_HEAP_BIN     := $(BUILD)/vulnerability_demo_c_hardened
VULC_THREE_SUBDIR := $(BUILD)/vulnerability_demo_c-three-hardened
VULC_THREE_BIN    := $(BUILD)/vulnerability_demo_c_three_hardened

.PHONY: all pass runtime-smoke runtime-test baseline hardened verify run-all clean

all: pass runtime-smoke baseline hardened

pass: $(BUILD)/QuickSafePass.so

$(BUILD):
	mkdir -p $@

$(BUILD)/QuickSafePass.so: pass/QuickSafePass.cpp | $(BUILD)
	$(CXX) -std=c++17 -fPIC -shared $< -o $@ $$($(LLVM_CONFIG) --cxxflags --ldflags --libs core passes support)

runtime-smoke: $(BUILD)/runtime_smoke
	$(BUILD)/runtime_smoke

$(BUILD)/runtime_smoke: tests/runtime_smoke.cpp runtime/qs_runtime.cpp runtime/qs_runtime.h | $(BUILD)
	$(CXX) -std=c++17 -g -O0 -pthread -I$(ROOT) tests/runtime_smoke.cpp runtime/qs_runtime.cpp -o $@

# 构建并运行 runtime 完整自测（覆盖 guard region、单页/多页、underflow/overflow、UAF、quarantine、并发、global）
runtime-test: $(BUILD)/runtime_test
	$(BUILD)/runtime_test

$(BUILD)/runtime_test: tests/runtime_test.cpp runtime/qs_runtime.cpp runtime/qs_runtime.h | $(BUILD)
	$(CXX) -std=c++17 -g -O0 -pthread -I$(ROOT) tests/runtime_test.cpp runtime/qs_runtime.cpp -o $@

baseline:
	$(MAKE) -C $(DEMO_DIR) BUILD_DIR=$(BUILD)/quickSafe-baseline TARGET=$(BUILD)/baseline_demo

# 加固构建: 经统一脚本以配置 JSON 路径为输入，透明拦截编译器
hardened: pass
	scripts/build_hardened.sh config/targets.json

verify:
	tests/verify.sh

run-all:
	scripts/run_all.sh

# 清理顶层生成的动态链接库/静态库/目标文件/可执行及中间目录，保留日志供审计
clean:
	rm -f $(PASS_SO) $(RUNTIME_OBJ) $(RUNTIME_LIB) $(SMOKE_BIN) $(TEST_BIN) \
	      $(BASELINE_BIN) $(HARDENED_BIN)
	rm -rf $(BASELINE_SUBDIR) $(HARDENED_SUBDIR) $(VULC_HEAP_SUBDIR) $(VULC_HEAP_BIN) \
	       $(VULC_THREE_SUBDIR) $(VULC_THREE_BIN)
