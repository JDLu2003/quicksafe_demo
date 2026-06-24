#!/usr/bin/env bash
# config/profiles.sh
# 加固构建 profile 注册表。由 scripts/build_hardened.sh source，不直接执行。
# 每个 profile 定义加固一个项目所需的全部参数，路径全相对 ROOT。
#
# lookup_profile <config-path>
#   成功: 设置并导出 DEMO_DIR / TARGET / BUILD_SUBDIR / LOG_NAME / LANG_KIND
#   失败: 打印错误到 stderr，返回非零
#
# 新增项目: 在 config/<name>.json 写目标配置，在此加一个 _p_<name>() 函数，并在 case 加一条分支。

lookup_profile() {
  case "$1" in
    config/targets.json)                            _p_quickSafe ;;
    config/vulnerability_demo_c_heap.json)          _p_vulc_heap ;;
    config/vulnerability_demo_c_three_samples.json) _p_vulc_three ;;
    *) echo "未注册的配置: $1" >&2; return 1 ;;
  esac
}

_p_quickSafe() {
  DEMO_DIR=demo/quickSafe
  TARGET=build/hardened_demo
  BUILD_SUBDIR=build/quickSafe-hardened
  LOG_NAME=pass
  LANG_KIND=cxx
}

_p_vulc_heap() {
  DEMO_DIR=demo/vulnerability_demo_c
  TARGET=build/vulnerability_demo_c_hardened
  BUILD_SUBDIR=build/vulnerability_demo_c-hardened
  LOG_NAME=vulnerability_demo_c-pass
  LANG_KIND=c
}

_p_vulc_three() {
  DEMO_DIR=demo/vulnerability_demo_c
  TARGET=build/vulnerability_demo_c_three_hardened
  BUILD_SUBDIR=build/vulnerability_demo_c-three-hardened
  LOG_NAME=vulnerability_demo_c_three_samples/pass
  LANG_KIND=c
}
