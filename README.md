# agent-engine

`agent-engine` 是基于 [GraphFlow C++](https://github.com/soundex-dele/graphflow-cpp) 的 C++17 Agent 工作流运行时。它将 LLM、工具、技能、权限控制和会话生命周期组织为可配置的图，并在同一仓库中提供 C++ API、Python SDK 与 Flutter SDK。

工作流拓扑由 [`examples/agent_workflow.json`](examples/agent_workflow.json) 描述，运行时通过 `graphflow::engine::GraphEngine` 构建；业务流程无需硬编码在 C++ 中。

## 核心能力

- Agent 生命周期：创建、提交请求、暂停/恢复、取消、销毁和事件订阅。
- ReAct 风格的模型与工具循环，支持流式进度、工具调用、用户提问与权限确认事件。
- OpenAI-compatible、Anthropic 和离线 Fake Provider。
- 内置工具管理、并发与超时控制、权限策略以及自定义工具注册。
- 技能发现与动态加载、历史裁剪、自动压缩、函数结果清理和系统提示词组装。
- JSON 驱动的工作流拓扑与启动期图校验。
- 面向语言绑定的稳定 C++ facade：`agent_engine_api`。
- 同仓库 SDK：Python 的 `Engine` / `Manager`，以及 Flutter 的 `AgentEngine` / `AgentManager`。

## 仓库关系

本仓库通过 `vendor/graphflow-cpp` Git submodule 固定底层 GraphFlow 版本；`graphflow-cpp` 还包含自己的嵌套 submodule，因此必须递归克隆。

```text
agent-engine
└── vendor/graphflow-cpp       # GraphFlow Core 与 GraphEngine
    └── utoolkit               # graphflow-cpp 的嵌套 submodule
```

Python 和 Flutter 的 Agent 封装位于本仓库的 `sdk/` 中。独立的 `graphflow-python` 仓库只封装 GraphEngine，不是 Agent Engine Python SDK 的依赖；目前也没有独立的 `graphflow-flutter` 仓库。

## 环境要求

构建 C++ 核心需要：

- Git
- CMake 3.16 或更高版本
- 支持 C++17 的编译器
- CURL
- 线程库（由 CMake 的 `Threads` 包解析）

Windows 推荐使用 Visual Studio 2022 和 vcpkg。假设已经设置 `VCPKG_ROOT`，可安装所需的 CURL：

```powershell
vcpkg install curl:x64-windows
```

测试和 SDK 还需要各自的依赖：

- C++ 测试：GTest 的 CMake config package。
- Python SDK：Python、pybind11、pytest。
- Flutter SDK：Flutter 3.22+、Dart 3.4+；当前原生插件仅支持 Windows。

## 获取源码

```powershell
git clone --recurse-submodules https://github.com/soundex-dele/agent-engine.git
cd agent-engine
```

如果仓库已经克隆但 submodule 不完整：

```powershell
git submodule update --init --recursive
```

## C++ 离线快速开始（Windows + vcpkg）

以下示例构建交互式 CLI，并使用 Fake Provider 离线运行；不需要 API key，也不会访问模型服务。

```powershell
cmake -S . -B build `
  -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --config Release
.\build\examples\cli\Release\agent_engine_cli.exe `
  examples\agent_workflow_config.fake.json
```

在 CLI 中输入消息并按 Enter 提交；Agent 提问时输入选项编号，权限请求输入 `y` 或 `n`，输入 `exit` 或 `quit` 退出。

### 连接真实模型

生产示例只从进程环境变量读取凭据。不要把 key 写入 JSON、源码、README 或提交记录；下面的值只是占位符：

```powershell
$env:OPENAI_API_KEY = "<your-api-key>"
.\build\examples\cli\Release\agent_engine_cli.exe `
  examples\agent_workflow_config.json
Remove-Item Env:OPENAI_API_KEY
```

[`examples/agent_workflow_config.json`](examples/agent_workflow_config.json) 只保存模型、超时、工具、技能和工作流等非敏感设置。`workflow.config_file` 等相对路径按进程工作目录解析，因此示例命令应从仓库根目录运行；自定义配置也应指向实际存在的工作流与技能目录。

Anthropic 配置将 `llm.provider` 设为 `anthropic`，并通过 `ANTHROPIC_API_KEY` 环境变量提供凭据。仓库内生产示例的 `skills.directory` 和 `skills.preload` 仍是拆分前占位配置；直接使用前请改为本机实际存在的技能目录/名称，或清空它们。离线 Fake 配置已使用空目录和空 preload，可直接运行。

## 在 CMake 项目中使用

本仓库当前适合通过 submodule 或源码目录配合 `add_subdirectory` 使用：

```cmake
add_subdirectory(path/to/agent-engine)
target_link_libraries(your_target PRIVATE agent-engine::agent-engine)
```

需要语言绑定使用的扁平 facade 时，链接实际目标 `agent_engine_api`。

仓库尚未提供需要文档承诺的独立安装包或 `find_package(agent-engine)` 配置。

## CMake 目标与选项

主要目标：

| 目标 | 说明 |
| --- | --- |
| `agent_engine` | C++17 静态运行时；别名为 `agent-engine::agent-engine` |
| `agent_engine_api` | 供 Python、Flutter 等语言绑定使用的稳定 C++ facade |
| `agent_engine_cli` | 交互式 CLI 与离线示例 |
| `_agent_engine_native` | pybind11 原生模块，仅启用 Python SDK 时生成 |
| `agent_engine_tests` | C++ 单元测试，仅启用测试时生成 |
| `agent_engine_public_api_compile_test` | 公共 API 编译测试，仅启用测试时生成 |

配置选项：

| 选项 | 默认值 | 说明 |
| --- | --- | --- |
| `AGENT_ENGINE_BUILD_EXAMPLES` | `ON` | 构建 CLI，并注册离线 smoke tests |
| `AGENT_ENGINE_BUILD_TESTS` | `OFF` | 构建 C++ 测试，需要 GTest |
| `AGENT_ENGINE_BUILD_PYTHON_SDK` | `OFF` | 构建 Python 原生扩展，需要 pybind11 |

作为上层项目引入时，本仓库会关闭 `vendor/graphflow-cpp` 自身的示例和测试，避免重复构建。

## 测试

### C++

Windows/vcpkg 可先安装 GTest：

```powershell
vcpkg install gtest:x64-windows
cmake -S . -B build-tests `
  -G "Visual Studio 17 2022" -A x64 `
  -DAGENT_ENGINE_BUILD_EXAMPLES=OFF `
  -DAGENT_ENGINE_BUILD_TESTS=ON `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build-tests --config Release
ctest --test-dir build-tests -C Release --output-on-failure
```

启用示例后，CTest 还会执行 Fake Provider CLI、生命周期与 facade smoke tests，它们都不需要网络或 API key。

### Python SDK

Python SDK 使用 pybind11 调用 `agent_engine_api`，不是纯 Python 实现。原生模块必须使用与当前 Python 解释器和目标平台匹配的工具链构建。

```powershell
python -m pip install pybind11 pytest pytest-asyncio
cmake -S . -B build-python `
  -G "Visual Studio 17 2022" -A x64 `
  -DAGENT_ENGINE_BUILD_PYTHON_SDK=ON `
  -DAGENT_ENGINE_BUILD_EXAMPLES=OFF `
  -Dpybind11_DIR="$(python -m pybind11 --cmakedir)" `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build-python --config Release --target _agent_engine_native
$env:PATH = "$env:VCPKG_ROOT\installed\x64-windows\bin;$env:PATH"
python -m pytest sdk/python/graphflow_agent_engine/tests -q
```

- `Engine`：高层、单 Agent、同步阻塞式接口。
- `Manager`：较底层的多 Agent、事件队列接口。
- 包含提问、权限、自定义工具、取消和事件流等类型化接口。

完整说明见 [`sdk/python/README.md`](sdk/python/README.md)。该 SDK 当前从本仓库源码构建原生扩展；不要把它与只封装 GraphEngine 的 `graphflow-python` 混淆。

最小 Python 配置同样必须设置工作流路径，例如 `EngineConfig(fake_provider=True, default_provider="fake", workflow_config_file=r"D:\path\to\agent-engine\examples\agent_workflow.json")`；建议传入绝对路径。

### Flutter SDK

```powershell
cd sdk\flutter
flutter pub get
flutter analyze
flutter test
```

- `AgentEngine`：单 Agent 的易用异步接口。
- `AgentManager`：多 Agent 与事件流接口。
- Dart 层 API 已定义，但原生插件目前只实现 Windows；Android、iOS、macOS 和 Linux 尚未接入。
- `flutter test` 主要验证 Dart 层；完整原生联调需要 Windows、C++ 构建依赖和可用的 vcpkg CURL。
- 创建引擎时必须把 `EngineConfig.workflowConfigFile` 指向仓库根的 `examples/agent_workflow.json`（建议使用绝对路径）；仅设置 `fakeProvider: true` 仍不足以通过配置校验。

运行 Windows UI 示例：

```powershell
cd sdk\flutter\example
flutter pub get
flutter run -d windows
```

完整说明见 [`sdk/flutter/README.md`](sdk/flutter/README.md)。

## 目录结构

```text
.
├── include/agent_engine/      # 公共 C++ 头文件
├── src/                       # C++ 运行时实现、节点、协议、工具与技能
├── api/                       # 稳定 C++ facade：agent_engine_api
├── examples/                  # 工作流、Fake/生产配置与 CLI
├── sdk/
│   ├── python/                # pybind11 扩展与 Python Engine/Manager
│   └── flutter/               # Dart API、Windows 插件与示例应用
├── tests/                     # C++ 单元测试与公共 API 编译测试
├── vendor/graphflow-cpp/      # 固定版本的 GraphFlow submodule
└── CMakeLists.txt
```

## 已知边界

- Fake Provider 适合验证工作流、生命周期、事件和 SDK 集成，不代表真实模型质量或网络行为。
- 示例配置中的相对路径依赖运行目录；嵌入其他应用时应使用可解析的工作流和技能路径。
- C++ 核心和 Python SDK 需要在目标平台本地构建。
- Flutter 原生桥当前仅支持 Windows。

## 相关仓库

- [graphflow-cpp](https://github.com/soundex-dele/graphflow-cpp)：GraphFlow C++ Core 与 GraphEngine，本仓库的底层依赖。
- [graphflow-python](https://github.com/soundex-dele/graphflow-python)：仅提供 GraphEngine 的 Python 封装。
- [quant-engine](https://github.com/soundex-dele/quant-engine)：基于 GraphFlow 的量化工作流引擎。
- [behaviortree](https://github.com/soundex-dele/behaviortree)：基于 GraphFlow 的行为树扩展。
