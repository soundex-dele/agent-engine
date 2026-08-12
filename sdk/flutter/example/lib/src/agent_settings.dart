import 'dart:convert';
import 'dart:io';

class AgentSettings {
  const AgentSettings({
    required this.provider,
    required this.model,
    required this.baseUrl,
    required this.apiKey,
    required this.workflow,
    required this.enableStreaming,
    required this.logLevel,
  });

  final String provider;
  final String model;
  final String baseUrl;
  final String apiKey;
  final String workflow;
  final bool enableStreaming;
  final String logLevel;

  static String get homeDirectory {
    final environment = Platform.environment;
    return environment['USERPROFILE'] ??
        environment['HOME'] ??
        Directory.current.path;
  }

  static String get settingsPath =>
      _join(_join(homeDirectory, '.graphflow'), 'settings.json');

  static AgentSettings defaults() => AgentSettings(
    provider: 'openai',
    model: 'deepseek-v4-pro',
    baseUrl: 'https://api.deepseek.com/v1',
    apiKey: '',
    workflow: _defaultWorkflowPath(),
    enableStreaming: false,
    logLevel: 'info',
  );

  static Future<AgentSettings> load() async {
    final fallback = defaults();
    try {
      final file = File(settingsPath);
      if (!await file.exists()) return fallback;
      final decoded = jsonDecode(await file.readAsString());
      if (decoded is! Map<String, dynamic>) return fallback;
      return AgentSettings(
        provider: _provider(decoded['provider'], fallback.provider),
        model: _string(decoded['model'], fallback.model),
        baseUrl: _string(decoded['base_url'], fallback.baseUrl),
        apiKey: _string(decoded['api_key'], fallback.apiKey),
        workflow: _string(decoded['workflow'], fallback.workflow),
        enableStreaming: decoded['enable_streaming'] is bool
            ? decoded['enable_streaming'] as bool
            : fallback.enableStreaming,
        logLevel: _string(decoded['log_level'], fallback.logLevel),
      );
    } on FormatException {
      return fallback;
    } on FileSystemException {
      return fallback;
    }
  }

  Future<void> save() async {
    final file = File(settingsPath);
    await file.parent.create(recursive: true);
    const encoder = JsonEncoder.withIndent('  ');
    await file.writeAsString(
      '${encoder.convert({'provider': provider, 'model': model, 'base_url': baseUrl, 'api_key': apiKey, 'workflow': workflow, 'enable_streaming': enableStreaming, 'log_level': logLevel})}\n',
    );
  }

  static String _provider(Object? value, String fallback) {
    final provider = value is String ? value.trim().toLowerCase() : '';
    return const {'fake', 'openai', 'anthropic'}.contains(provider)
        ? provider
        : fallback;
  }

  static String _string(Object? value, String fallback) {
    return value is String ? value : fallback;
  }

  static String _defaultWorkflowPath() {
    final relative = _join(
      _join(_join('engine', 'agent_engine'), 'examples'),
      'agent_workflow.json',
    );
    var directory = Directory.current.absolute;
    for (var depth = 0; depth < 12; depth++) {
      final candidate = _join(directory.path, relative);
      if (File(candidate).existsSync()) return candidate;
      final parent = directory.parent;
      if (parent.path == directory.path) break;
      directory = parent;
    }
    return _join(Directory.current.path, relative);
  }

  static String _join(String first, String second) {
    return '$first${Platform.pathSeparator}$second';
  }
}
