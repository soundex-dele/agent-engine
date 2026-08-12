# GraphFlow Agent Engine Flutter SDK

此 SDK 与 C++ Agent Engine 位于同一仓库，Windows 插件直接构建仓库根目录的
`agent_engine_api`，GraphFlow 底座来自根目录的 `vendor/graphflow-cpp` submodule。

Flutter/Dart 封装，与 Python SDK 的两层接口保持一致：

- `AgentEngine`：单 Agent 的易用异步接口，提供 `query`、消息回调、提问回调和上下文清理。
- `AgentManager`：多 Agent 的底层接口，提供创建、提交、恢复、取消、销毁和事件流。

当前原生插件支持 Windows，并直接编译仓库内的 `agent_engine_api`。Android、iOS、macOS 和 Linux 可在保持 Dart API 不变的情况下增加各自的原生桥接。

## 使用

```dart
import 'package:graphflow_agent_engine/graphflow_agent_engine.dart';

Future<void> main() async {
  final engine = await AgentEngine.create(
    const EngineConfig(llmModel: 'gpt-4.1'),
    credentials: const Credentials(apiKey: 'your-api-key'),
  );

  engine.onMessage = (message) {
    // 处理流式文本和工具调用事件。
  };
  engine.onQuestion = (question) async {
    final option = question.options.first;
    return AgentAnswer(
      text: option.label,
      selectedValues: [option.value],
    );
  };

  try {
    final result = await engine.query('分析当前项目结构');
    print(result.finalAnswer);
  } finally {
    await engine.close();
  }
}
```

离线调试可以使用 `EngineConfig(fakeProvider: true)`，无需 API key。

## UI 示例

仓库包含一个完整的 Windows 对话界面，支持模型配置、流式消息、工具调用、Agent 提问、取消任务和清空上下文：

示例会读取并更新与 Python GUI 相同的 `~/.graphflow/settings.json`，包括 provider、模型、API 地址、API key、workflow、streaming 和日志级别。

```powershell
cd sdk/flutter/example
flutter pub get
flutter run -d windows
```

## 开发命令

```powershell
cd sdk/flutter
flutter pub get
flutter analyze
flutter test
```

Windows 示例应用构建时，插件的 CMake 会从本仓库源码构建 GraphFlow。系统需要满足主项目的 CMake、CURL 和 C++17 依赖要求。
