import 'dart:async';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:graphflow_agent_engine/graphflow_agent_engine.dart';

import 'agent_settings.dart';
import 'chat_entry.dart';
import 'widgets/chat_bubble.dart';
import 'widgets/chat_composer.dart';
import 'widgets/config_panel.dart';

class AgentChatApp extends StatelessWidget {
  const AgentChatApp({super.key});

  @override
  Widget build(BuildContext context) {
    const seed = Color(0xFF6558D3);
    return MaterialApp(
      debugShowCheckedModeBanner: false,
      title: 'GraphFlow Agent Studio',
      theme: ThemeData(
        colorScheme: ColorScheme.fromSeed(
          seedColor: seed,
          brightness: Brightness.light,
          surface: const Color(0xFFF8F8FC),
        ),
        scaffoldBackgroundColor: const Color(0xFFF4F4F9),
        useMaterial3: true,
        inputDecorationTheme: const InputDecorationTheme(
          border: OutlineInputBorder(
            borderRadius: BorderRadius.all(Radius.circular(12)),
          ),
          filled: true,
        ),
        cardTheme: const CardThemeData(elevation: 0, margin: EdgeInsets.zero),
      ),
      darkTheme: ThemeData(
        colorScheme: ColorScheme.fromSeed(
          seedColor: seed,
          brightness: Brightness.dark,
        ),
        useMaterial3: true,
      ),
      home: const AgentChatPage(),
    );
  }
}

class AgentChatPage extends StatefulWidget {
  const AgentChatPage({super.key});

  @override
  State<AgentChatPage> createState() => _AgentChatPageState();
}

class _AgentChatPageState extends State<AgentChatPage> {
  final _apiKeyController = TextEditingController();
  final _baseUrlController = TextEditingController();
  final _modelController = TextEditingController(text: 'gpt-4.1');
  final _workflowController = TextEditingController();
  final _systemPromptController = TextEditingController(
    text: 'You are a concise and helpful engineering assistant.',
  );
  final _messageController = TextEditingController();
  final _scrollController = ScrollController();
  final _messageFocus = FocusNode();
  final List<ChatEntry> _entries = [];

  AgentEngine? _engine;
  String _provider = 'fake';
  bool _enableSkills = true;
  bool _enableStreaming = false;
  bool _settingsLoading = true;
  bool _connecting = false;
  bool _running = false;
  String _logLevel = 'info';
  int _nextId = 0;
  int? _activeAnswerId;
  String _status = '未连接';

  bool get _connected => _engine != null;

  @override
  void initState() {
    super.initState();
    _addEntry(
      ChatEntryKind.system,
      '应用会读取 ~/.graphflow/settings.json。你也可以在左侧切换 Provider 并重新连接。',
      title: '欢迎使用 GraphFlow Agent Studio',
      scroll: false,
    );
    unawaited(_loadSettings());
  }

  @override
  void dispose() {
    unawaited(_engine?.close());
    _apiKeyController.dispose();
    _baseUrlController.dispose();
    _modelController.dispose();
    _workflowController.dispose();
    _systemPromptController.dispose();
    _messageController.dispose();
    _scrollController.dispose();
    _messageFocus.dispose();
    super.dispose();
  }

  Future<void> _loadSettings() async {
    final settings = await AgentSettings.load();
    if (!mounted) return;
    _apiKeyController.text = settings.apiKey;
    _baseUrlController.text = settings.baseUrl;
    _modelController.text = settings.model;
    _workflowController.text = settings.workflow;
    setState(() {
      _provider = settings.provider;
      _enableStreaming = settings.enableStreaming;
      _logLevel = settings.logLevel;
      _settingsLoading = false;
      _status = '已读取 ${AgentSettings.settingsPath}';
    });
    try {
      await AgentManager.initializeLogging(level: settings.logLevel);
    } catch (_) {
      // Logging is optional, and the MethodChannel is unavailable in widget
      // tests. Agent creation will still surface any real plugin failure.
    }
  }

  AgentSettings _currentSettings() => AgentSettings(
    provider: _provider,
    model: _modelController.text.trim(),
    baseUrl: _baseUrlController.text.trim(),
    apiKey: _apiKeyController.text.trim(),
    workflow: _workflowController.text.trim(),
    enableStreaming: _enableStreaming,
    logLevel: _logLevel,
  );

  Future<void> _persistSettings() async {
    try {
      await _currentSettings().save();
    } on FileSystemException catch (error) {
      if (mounted) _showError('保存 settings.json 失败', error);
    }
  }

  String _resolvedApiKey() {
    final configured = _apiKeyController.text.trim();
    if (configured.isNotEmpty || _provider == 'fake') return configured;
    final environmentName = _provider == 'anthropic'
        ? 'ANTHROPIC_API_KEY'
        : 'OPENAI_API_KEY';
    return Platform.environment[environmentName] ?? '';
  }

  Future<void> _connect() async {
    if (_settingsLoading || _connecting || _running) return;
    setState(() {
      _connecting = true;
      _status = '正在初始化…';
    });
    try {
      final isFake = _provider == 'fake';
      final workflow = _workflowController.text.trim();
      if (workflow.isEmpty || !File(workflow).existsSync()) {
        throw ConfigValidationException(
          workflow.isEmpty
              ? 'settings.json 中未配置 workflow 路径'
              : 'workflow 文件不存在：$workflow',
        );
      }
      final apiKey = _resolvedApiKey();
      if (!isFake && apiKey.isEmpty) {
        final environmentName = _provider == 'anthropic'
            ? 'ANTHROPIC_API_KEY'
            : 'OPENAI_API_KEY';
        throw MissingApiKeyException(
          '请在 ${AgentSettings.settingsPath}、界面或 $environmentName 中配置 API Key',
        );
      }
      final model = isFake ? '' : _modelController.text.trim();
      await _engine?.close();
      final engine = await AgentEngine.create(
        EngineConfig(
          fakeProvider: isFake,
          defaultProvider: _provider,
          llmModel: model,
          llmBaseUrl: _baseUrlController.text.trim(),
          enableStreaming: _enableStreaming,
          enableSkills: _enableSkills,
          systemPrompt: _systemPromptController.text.trim(),
          workflowConfigFile: workflow,
        ),
        credentials: Credentials(
          apiKey: apiKey,
          baseUrl: _baseUrlController.text.trim(),
          model: model,
        ),
      );
      engine.onMessage = _onSdkMessage;
      engine.onQuestion = _answerQuestion;
      if (!mounted) {
        await engine.close();
        return;
      }
      setState(() {
        _engine = engine;
        _status = isFake ? '离线演示已就绪' : '模型已连接';
      });
      await _persistSettings();
      _addEntry(
        ChatEntryKind.system,
        isFake
            ? 'Fake Provider 初始化完成，可以开始离线体验。'
            : 'Agent 已创建，Provider：$_provider，模型：$model',
        title: '连接成功',
      );
    } catch (error) {
      if (!mounted) return;
      setState(() {
        _engine = null;
        _status = '连接失败';
      });
      _showError('初始化 Agent 失败', error);
    } finally {
      if (mounted) setState(() => _connecting = false);
    }
  }

  Future<void> _send() async {
    final text = _messageController.text.trim();
    if (text.isEmpty || _running || _connecting) return;
    if (_engine == null) {
      await _connect();
      if (_engine == null) return;
    }

    _messageController.clear();
    _addEntry(ChatEntryKind.user, text);
    final answerId = _addEntry(ChatEntryKind.assistant, '');
    setState(() {
      _running = true;
      _activeAnswerId = answerId;
      _status = 'Agent 正在运行…';
    });

    try {
      final result = await _engine!.query(text);
      if (!mounted) return;
      _replaceEntry(
        answerId,
        content: result.finalAnswer.isNotEmpty
            ? result.finalAnswer
            : result.errorMessage,
        isError: !result.success,
      );
      setState(() {
        _status = switch (result.status) {
          QueryStatus.completed =>
            '完成 · ${result.tokenUsage.totalTokens} tokens · ${result.duration.inMilliseconds} ms',
          QueryStatus.failed => '执行失败',
          QueryStatus.cancelled => '已取消',
        };
      });
    } catch (error) {
      if (!mounted) return;
      _replaceEntry(answerId, content: error.toString(), isError: true);
      setState(() => _status = '执行失败');
    } finally {
      if (mounted) {
        setState(() {
          _running = false;
          _activeAnswerId = null;
        });
        _messageFocus.requestFocus();
        _scrollToBottom();
      }
    }
  }

  void _onSdkMessage(SdkMessage message) {
    if (!mounted) return;
    switch (message.type) {
      case 'progress':
        if (message.subtype == 'thinking') {
          setState(() {
            _status = message.content.isEmpty
                ? 'Agent 正在思考…'
                : '思考：${message.content}';
          });
        } else if (_activeAnswerId != null && message.content.isNotEmpty) {
          final index = _entries.indexWhere(
            (entry) => entry.id == _activeAnswerId,
          );
          if (index >= 0) {
            _replaceEntry(
              _activeAnswerId!,
              content: '${_entries[index].content}${message.content}',
            );
          }
        }
      case 'tool_use':
        _addEntry(
          ChatEntryKind.tool,
          message.content,
          title: '调用工具 · ${message.toolName}',
        );
      case 'tool_result':
        _addEntry(
          ChatEntryKind.tool,
          message.isError ? message.errorMessage : message.content,
          title: message.isError ? '工具执行失败' : '工具执行完成',
          isError: message.isError,
        );
    }
  }

  Future<AgentAnswer> _answerQuestion(AgentQuestion question) async {
    if (!mounted) return const AgentAnswer(text: 'cancel');
    final customController = TextEditingController();
    final answer = await showDialog<AgentAnswer>(
      context: context,
      barrierDismissible: false,
      builder: (context) => AlertDialog(
        icon: const Icon(Icons.help_outline_rounded),
        title: Text(question.header.isEmpty ? 'Agent 需要确认' : question.header),
        content: SizedBox(
          width: 480,
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Text(question.question),
              const SizedBox(height: 16),
              for (final option in question.options)
                Padding(
                  padding: const EdgeInsets.only(bottom: 8),
                  child: OutlinedButton(
                    onPressed: () => Navigator.pop(
                      context,
                      AgentAnswer(
                        text: option.label,
                        selectedValues: [
                          option.value.isEmpty ? option.label : option.value,
                        ],
                      ),
                    ),
                    child: Align(
                      alignment: Alignment.centerLeft,
                      child: Padding(
                        padding: const EdgeInsets.symmetric(vertical: 8),
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            Text(option.label),
                            if (option.description.isNotEmpty)
                              Text(
                                option.description,
                                style: Theme.of(context).textTheme.bodySmall,
                              ),
                          ],
                        ),
                      ),
                    ),
                  ),
                ),
              TextField(
                controller: customController,
                decoration: const InputDecoration(
                  labelText: '自定义回答',
                  prefixIcon: Icon(Icons.edit_outlined),
                ),
                onSubmitted: (value) {
                  if (value.trim().isNotEmpty) {
                    Navigator.pop(context, AgentAnswer(text: value.trim()));
                  }
                },
              ),
            ],
          ),
        ),
        actions: [
          TextButton(
            onPressed: () =>
                Navigator.pop(context, const AgentAnswer(text: 'cancel')),
            child: const Text('取消任务'),
          ),
          FilledButton(
            onPressed: () {
              final value = customController.text.trim();
              if (value.isNotEmpty) {
                Navigator.pop(context, AgentAnswer(text: value));
              }
            },
            child: const Text('提交回答'),
          ),
        ],
      ),
    );
    customController.dispose();
    return answer ?? const AgentAnswer(text: 'cancel');
  }

  Future<void> _cancel() async {
    if (!_running || _engine == null) return;
    try {
      await _engine!.cancel();
      if (mounted) setState(() => _status = '正在取消…');
    } catch (error) {
      _showError('取消失败', error);
    }
  }

  Future<void> _clear() async {
    if (_running) return;
    try {
      await _engine?.clearMessages();
      if (!mounted) return;
      setState(() {
        _entries.clear();
        _status = _connected ? '会话已清空' : '未连接';
      });
      _addEntry(ChatEntryKind.system, '可以开始一个全新的会话。', title: '上下文已清空');
    } catch (error) {
      _showError('清空会话失败', error);
    }
  }

  int _addEntry(
    ChatEntryKind kind,
    String content, {
    String title = '',
    bool isError = false,
    bool scroll = true,
  }) {
    final id = _nextId++;
    if (mounted) {
      setState(() {
        _entries.add(
          ChatEntry(
            id: id,
            kind: kind,
            title: title,
            content: content,
            isError: isError,
          ),
        );
      });
      if (scroll) _scrollToBottom();
    }
    return id;
  }

  void _replaceEntry(int id, {required String content, bool? isError}) {
    if (!mounted) return;
    setState(() {
      final index = _entries.indexWhere((entry) => entry.id == id);
      if (index >= 0) {
        _entries[index] = _entries[index].copyWith(
          content: content,
          isError: isError,
        );
      }
    });
    _scrollToBottom();
  }

  void _scrollToBottom() {
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (!_scrollController.hasClients) return;
      _scrollController.animateTo(
        _scrollController.position.maxScrollExtent,
        duration: const Duration(milliseconds: 240),
        curve: Curves.easeOut,
      );
    });
  }

  void _showError(String title, Object error) {
    if (!mounted) return;
    _addEntry(
      ChatEntryKind.error,
      error.toString(),
      title: title,
      isError: true,
    );
  }

  @override
  Widget build(BuildContext context) {
    return Shortcuts(
      shortcuts: const {
        SingleActivator(LogicalKeyboardKey.enter, control: true): _SendIntent(),
      },
      child: Actions(
        actions: {
          _SendIntent: CallbackAction<_SendIntent>(onInvoke: (_) => _send()),
        },
        child: Scaffold(
          body: SafeArea(
            child: LayoutBuilder(
              builder: (context, constraints) {
                final wide = constraints.maxWidth >= 900;
                final config = ConfigPanel(
                  apiKeyController: _apiKeyController,
                  baseUrlController: _baseUrlController,
                  modelController: _modelController,
                  workflowController: _workflowController,
                  systemPromptController: _systemPromptController,
                  provider: _provider,
                  enableSkills: _enableSkills,
                  enableStreaming: _enableStreaming,
                  settingsPath: AgentSettings.settingsPath,
                  connected: _connected,
                  busy: _settingsLoading || _connecting || _running,
                  onProviderChanged: (value) {
                    setState(() => _provider = value);
                  },
                  onSkillsChanged: (value) {
                    setState(() => _enableSkills = value);
                  },
                  onStreamingChanged: (value) {
                    setState(() => _enableStreaming = value);
                  },
                  onConnect: _connect,
                );
                return Row(
                  children: [
                    if (wide) SizedBox(width: 320, child: config),
                    Expanded(
                      child: _ChatWorkspace(
                        entries: _entries,
                        status: _status,
                        connected: _connected,
                        running: _running,
                        connecting: _settingsLoading || _connecting,
                        scrollController: _scrollController,
                        messageController: _messageController,
                        messageFocus: _messageFocus,
                        onSend: _send,
                        onCancel: _cancel,
                        onClear: _clear,
                        settings: wide ? null : config,
                      ),
                    ),
                  ],
                );
              },
            ),
          ),
        ),
      ),
    );
  }
}

class _SendIntent extends Intent {
  const _SendIntent();
}

class _ChatWorkspace extends StatelessWidget {
  const _ChatWorkspace({
    required this.entries,
    required this.status,
    required this.connected,
    required this.running,
    required this.connecting,
    required this.scrollController,
    required this.messageController,
    required this.messageFocus,
    required this.onSend,
    required this.onCancel,
    required this.onClear,
    this.settings,
  });

  final List<ChatEntry> entries;
  final String status;
  final bool connected;
  final bool running;
  final bool connecting;
  final ScrollController scrollController;
  final TextEditingController messageController;
  final FocusNode messageFocus;
  final VoidCallback onSend;
  final VoidCallback onCancel;
  final VoidCallback onClear;
  final Widget? settings;

  @override
  Widget build(BuildContext context) {
    return Column(
      children: [
        Container(
          height: 72,
          padding: const EdgeInsets.symmetric(horizontal: 24),
          decoration: BoxDecoration(
            color: Theme.of(context).colorScheme.surface,
            border: Border(
              bottom: BorderSide(
                color: Theme.of(context).colorScheme.outlineVariant,
              ),
            ),
          ),
          child: Row(
            children: [
              Container(
                width: 38,
                height: 38,
                decoration: BoxDecoration(
                  color: Theme.of(context).colorScheme.primaryContainer,
                  borderRadius: BorderRadius.circular(11),
                ),
                child: const Icon(Icons.hub_outlined),
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Column(
                  mainAxisAlignment: MainAxisAlignment.center,
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      'GraphFlow Agent Studio',
                      style: Theme.of(context).textTheme.titleMedium?.copyWith(
                        fontWeight: FontWeight.w700,
                      ),
                    ),
                    Row(
                      children: [
                        Container(
                          width: 7,
                          height: 7,
                          decoration: BoxDecoration(
                            color: running
                                ? Colors.orange
                                : connected
                                ? Colors.green
                                : Colors.grey,
                            shape: BoxShape.circle,
                          ),
                        ),
                        const SizedBox(width: 7),
                        Flexible(
                          child: Text(
                            status,
                            overflow: TextOverflow.ellipsis,
                            style: Theme.of(context).textTheme.bodySmall,
                          ),
                        ),
                      ],
                    ),
                  ],
                ),
              ),
              IconButton(
                tooltip: '清空上下文',
                onPressed: running ? null : onClear,
                icon: const Icon(Icons.delete_sweep_outlined),
              ),
              if (settings != null)
                IconButton(
                  tooltip: '连接设置',
                  onPressed: () => showModalBottomSheet<void>(
                    context: context,
                    isScrollControlled: true,
                    builder: (context) => SizedBox(
                      height: MediaQuery.sizeOf(context).height * 0.9,
                      child: settings,
                    ),
                  ),
                  icon: const Icon(Icons.tune_rounded),
                ),
            ],
          ),
        ),
        Expanded(
          child: SelectionArea(
            child: ListView.builder(
              controller: scrollController,
              padding: const EdgeInsets.fromLTRB(24, 24, 24, 12),
              itemCount: entries.length,
              itemBuilder: (context, index) =>
                  ChatBubble(entry: entries[index]),
            ),
          ),
        ),
        ChatComposer(
          controller: messageController,
          focusNode: messageFocus,
          running: running,
          connecting: connecting,
          onSend: onSend,
          onCancel: onCancel,
        ),
      ],
    );
  }
}
