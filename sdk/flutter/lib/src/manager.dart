import 'dart:async';

import 'exceptions.dart';
import 'platform.dart';
import 'types.dart';

class AgentManager {
  AgentManager({AgentEnginePlatform? platform})
      : _platform = platform ?? AgentEnginePlatform.instance {
    _events = _platform.events.map(AgentEvent.fromMap).asBroadcastStream();
  }

  final AgentEnginePlatform _platform;
  late final Stream<AgentEvent> _events;
  bool _stopped = false;

  Stream<AgentEvent> get events => _events;

  static Future<void> initializeLogging({
    String level = 'info',
    String pattern = '',
  }) async {
    await AgentEnginePlatform.instance.invoke('initializeLogging', {
      'level': level,
      'pattern': pattern,
    });
  }

  Future<String> createAgent(
    EngineConfig config, {
    Credentials credentials = const Credentials(),
  }) async {
    _ensureAlive();
    final result = await _platform.invoke('createAgent', {
      'configJson': config.toJson(model: credentials.model),
      'credentials': credentials.toMap(),
    });
    final status = _enumStatus(
      CreateStatus.values,
      result['status'],
      CreateStatus.internalError,
    );
    final message = result['errorMessage'] as String? ?? '';
    switch (status) {
      case CreateStatus.accepted:
        return result['agentId'] as String? ?? '';
      case CreateStatus.missingApiKey:
        throw MissingApiKeyException(message);
      case CreateStatus.configurationError:
        throw ConfigValidationException(message);
      case CreateStatus.stopped:
        throw EngineStoppedException(message);
      case CreateStatus.internalError:
        throw AgentEngineException(
          message.isEmpty ? 'Unable to create agent' : message,
        );
    }
  }

  Future<DestroyStatus> destroyAgent(String agentId) async => _operation(
        'destroyAgent',
        agentId,
        DestroyStatus.values,
        DestroyStatus.stopped,
      );

  Future<SubmitStatus> submit(String agentId, String text) async => _operation(
        'submit',
        agentId,
        SubmitStatus.values,
        SubmitStatus.stopped,
        {'text': text},
      );

  Future<ResumeStatus> resume(String agentId, AgentAnswer answer) async =>
      _operation('resume', agentId, ResumeStatus.values, ResumeStatus.stopped, {
        'answer': answer.toMap(),
      });

  Future<CancelStatus> cancel(String agentId) async =>
      _operation('cancel', agentId, CancelStatus.values, CancelStatus.stopped);

  Future<T> _operation<T extends Enum>(
    String method,
    String agentId,
    List<T> values,
    T fallback, [
    Map<String, Object?> extra = const {},
  ]) async {
    _ensureAlive();
    final result = await _platform.invoke(method, {
      'agentId': agentId,
      ...extra,
    });
    return _enumStatus(values, result['status'], fallback);
  }

  Future<void> stop() async {
    if (_stopped) return;
    _stopped = true;
    await _platform.invoke('stop');
  }

  void _ensureAlive() {
    if (_stopped) {
      throw const EngineStoppedException('Agent manager has been stopped');
    }
  }
}

T _enumStatus<T extends Enum>(List<T> values, Object? raw, T fallback) {
  final wire = raw?.toString() ?? '';
  for (final value in values) {
    final candidate = value.name.replaceAllMapped(
      RegExp(r'[A-Z]'),
      (match) => '_${match.group(0)!.toLowerCase()}',
    );
    if (candidate == wire) return value;
  }
  return fallback;
}
