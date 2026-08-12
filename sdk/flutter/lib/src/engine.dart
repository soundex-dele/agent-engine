import 'dart:async';

import 'exceptions.dart';
import 'manager.dart';
import 'platform.dart';
import 'types.dart';

typedef MessageCallback = void Function(SdkMessage message);
typedef QuestionCallback = FutureOr<AgentAnswer> Function(
    AgentQuestion question);

class AgentEngine {
  AgentEngine._({
    required AgentManager manager,
    required String agentId,
    required EngineConfig config,
    required Credentials credentials,
  })  : _manager = manager,
        _agentId = agentId,
        _config = config,
        _credentials = credentials;

  static Future<AgentEngine> create(
    EngineConfig config, {
    Credentials credentials = const Credentials(),
    AgentEnginePlatform? platform,
  }) async {
    final manager = AgentManager(platform: platform);
    final id = await manager.createAgent(config, credentials: credentials);
    return AgentEngine._(
      manager: manager,
      agentId: id,
      config: config,
      credentials: credentials,
    );
  }

  final AgentManager _manager;
  final EngineConfig _config;
  final Credentials _credentials;
  String _agentId;
  bool _closed = false;
  bool _querying = false;
  final List<SdkMessage> _messages = [];
  MessageCallback? onMessage;
  QuestionCallback? onQuestion;

  String get agentId => _agentId;
  List<SdkMessage> get messages => List.unmodifiable(_messages);

  Future<QueryResult> query(String text) async {
    _ensureAlive();
    if (_querying) {
      throw const AgentEngineException(
        'A query is already running',
        code: 'busy',
      );
    }
    _querying = true;
    final stopwatch = Stopwatch()..start();
    final terminal = Completer<QueryResult>();
    late StreamSubscription<AgentEvent> subscription;
    _messages.add(SdkMessage(type: 'user', content: text));

    subscription =
        _manager.events.where((event) => event.agentId == _agentId).listen(
      (event) async {
        try {
          switch (event.type) {
            case EventType.progress:
              _emit(
                SdkMessage(
                  type: 'progress',
                  subtype: event.progressCategory == ProgressCategory.thinking
                      ? 'thinking'
                      : 'text',
                  content: event.content,
                ),
              );
            case EventType.toolStart:
              _emit(
                SdkMessage(
                  type: 'tool_use',
                  content: event.toolCall?.input ?? '',
                  toolName: event.toolCall?.name ?? '',
                  toolUseId: event.toolCall?.id ?? '',
                ),
              );
            case EventType.toolEnd:
              _emit(
                SdkMessage(
                  type: 'tool_result',
                  content: event.toolCall?.result ?? '',
                  isError: event.toolCall?.status == ToolCallStatus.failed,
                  errorMessage: event.toolCall?.errorMessage ?? '',
                ),
              );
            case EventType.question:
              await _answerQuestion(
                event.question ?? const AgentQuestion(),
              );
            case EventType.completed:
              _messages.add(
                SdkMessage(type: 'result', content: event.content),
              );
              if (!terminal.isCompleted) {
                terminal.complete(
                  QueryResult(
                    status: QueryStatus.completed,
                    finalAnswer: event.content,
                    tokenUsage: event.usage ?? const TokenUsage(),
                    duration: stopwatch.elapsed,
                    queryId: event.queryId.isNotEmpty
                        ? event.queryId
                        : '${event.requestId}',
                  ),
                );
              }
            case EventType.failed:
              if (!terminal.isCompleted) {
                terminal.complete(
                  QueryResult(
                    status: QueryStatus.failed,
                    errorMessage: event.errorMessage,
                    duration: stopwatch.elapsed,
                    queryId: event.queryId,
                  ),
                );
              }
            case EventType.cancelled:
              if (!terminal.isCompleted) {
                terminal.complete(
                  QueryResult(
                    status: QueryStatus.cancelled,
                    errorMessage: event.errorMessage,
                    duration: stopwatch.elapsed,
                    queryId: event.queryId,
                  ),
                );
              }
            default:
              break;
          }
        } catch (error, stackTrace) {
          if (!terminal.isCompleted) {
            terminal.completeError(error, stackTrace);
          }
        }
      },
      onError: (Object error, StackTrace stackTrace) {
        if (!terminal.isCompleted) {
          terminal.completeError(error, stackTrace);
        }
      },
    );

    try {
      final status = await _manager.submit(_agentId, text);
      if (status != SubmitStatus.accepted) {
        throw AgentEngineException(
          'Submit rejected: ${status.name}',
          code: status.name,
        );
      }
      return await terminal.future;
    } finally {
      stopwatch.stop();
      await subscription.cancel();
      _querying = false;
    }
  }

  Future<void> _answerQuestion(AgentQuestion question) async {
    AgentAnswer answer;
    if (onQuestion != null) {
      answer = await onQuestion!(question);
    } else if (question.options.isNotEmpty) {
      final first = question.options.first;
      answer = AgentAnswer(
        text: first.label.isNotEmpty ? first.label : first.value,
        selectedValues: [first.value.isNotEmpty ? first.value : first.label],
      );
    } else {
      answer = const AgentAnswer(text: 'ok');
    }
    await _manager.resume(_agentId, answer);
  }

  void _emit(SdkMessage message) {
    _messages.add(message);
    onMessage?.call(message);
  }

  Future<void> clearMessages() async {
    _ensureAlive();
    if (_querying) {
      throw const AgentEngineException(
        'Cannot clear messages while querying',
        code: 'busy',
      );
    }
    await _manager.destroyAgent(_agentId);
    _agentId = await _manager.createAgent(_config, credentials: _credentials);
    _messages.clear();
  }

  Future<CancelStatus> cancel() => _manager.cancel(_agentId);

  Future<void> close() async {
    if (_closed) return;
    _closed = true;
    await _manager.stop();
  }

  void _ensureAlive() {
    if (_closed) {
      throw const EngineStoppedException('Agent engine has been closed');
    }
  }
}
