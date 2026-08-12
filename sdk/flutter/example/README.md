# GraphFlow Agent Studio

`graphflow_agent_engine` 的 Windows UI 示例，展示以下能力：

- Fake Provider 离线体验和真实 OpenAI 兼容服务配置。
- 流式回答、思考状态与 token/耗时统计。
- 工具调用及工具结果展示。
- Agent 中途提问的选项和自定义回答。
- 取消任务、清空上下文、重新连接。
- 宽屏侧边栏和窄屏设置面板。

应用启动时会读取与 Python GUI 相同的配置文件：

```text
~/.graphflow/settings.json
```

支持 `provider`、`model`、`base_url`、`api_key`、`workflow`、`enable_streaming` 和 `log_level`。点击“应用配置并重连”时会把当前界面配置写回该文件。`workflow` 必须指向有效的 Agent Workflow JSON。

运行：

```powershell
cd sdk/flutter/example
flutter pub get
flutter run -d windows
```

首次构建会编译 GraphFlow C++ 原生依赖。Windows 环境需配置 `VCPKG_ROOT`，并安装主项目需要的 CURL 等依赖。
