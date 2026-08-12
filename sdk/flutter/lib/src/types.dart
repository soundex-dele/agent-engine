import 'dart:convert';

enum QueryStatus { completed, failed, cancelled }

enum EventType {
  created,
  destroyed,
  started,
  progress,
  question,
  toolStart,
  toolEnd,
  cancelRequested,
  cancelled,
  completed,
  failed,
}

enum ProgressCategory {
  thinking,
  content,
  tool,
  compact,
  skill,
  persistence,
  warning,
}

enum ToolCallStatus { succeeded, failed, cancelled }

enum ErrorCode {
  none,
  configuration,
  missingApiKey,
  invalidWorkflow,
  transport,
  cancelled,
  stopped,
  internal,
}

enum CreateStatus {
  accepted,
  stopped,
  configurationError,
  missingApiKey,
  internalError,
}

enum SubmitStatus { accepted, busy, stopped, agentNotFound }

enum ResumeStatus {
  accepted,
  notWaitingForUser,
  alreadyResolved,
  cancelled,
  stopped,
  agentNotFound,
}

enum CancelStatus { accepted, notRunning, stopped, agentNotFound }

enum DestroyStatus { accepted, agentNotFound, stopped }

String _snake(Enum value) => value.name.replaceAllMapped(
      RegExp(r'[A-Z]'),
      (match) => '_${match.group(0)!.toLowerCase()}',
    );

T _enumByWire<T extends Enum>(Iterable<T> values, Object? value, T fallback) {
  final wire = value?.toString() ?? '';
  return values.cast<T>().firstWhere(
        (item) => _snake(item) == wire,
        orElse: () => fallback,
      );
}

class Credentials {
  const Credentials({this.apiKey = '', this.baseUrl = '', this.model = ''});
  final String apiKey;
  final String baseUrl;
  final String model;

  Map<String, Object?> toMap() => {
        'apiKey': apiKey,
        'baseUrl': baseUrl,
        'model': model,
      };
}

class EngineConfig {
  const EngineConfig({
    this.maxTurns = 100,
    this.timeoutSeconds = 300,
    this.maxToolRounds = 12,
    this.maxAgentDepth = 5,
    this.maxHistoryRounds = 50,
    this.enableAutoCompact = true,
    this.defaultProvider = 'openai',
    this.enableStreaming = false,
    this.llmBaseUrl = '',
    this.llmModel = '',
    this.enablePermissions = false,
    this.enableSkills = true,
    this.skillsDirectory = '',
    this.systemPrompt = '',
    this.workingDirectory = '',
    this.fakeProvider = false,
    this.workflowConfigFile = '',
  });

  final int maxTurns;
  final int timeoutSeconds;
  final int maxToolRounds;
  final int maxAgentDepth;
  final int maxHistoryRounds;
  final bool enableAutoCompact;
  final String defaultProvider;
  final bool enableStreaming;
  final String llmBaseUrl;
  final String llmModel;
  final bool enablePermissions;
  final bool enableSkills;
  final String skillsDirectory;
  final String systemPrompt;
  final String workingDirectory;
  final bool fakeProvider;
  final String workflowConfigFile;

  Map<String, Object?> toMap({String model = ''}) => {
        'fake_provider': fakeProvider,
        'openai': {'model': model.isNotEmpty ? model : llmModel},
        'llm': {
          'provider': defaultProvider,
          'model': model.isNotEmpty ? model : llmModel,
          'base_url': llmBaseUrl,
          'streaming': enableStreaming,
        },
        'agent': {
          'max_tool_rounds': maxToolRounds,
          'max_agent_depth': maxAgentDepth,
          'max_turns': maxTurns,
          'timeout_ms': timeoutSeconds * 1000,
        },
        'tools': {'permissions': enablePermissions},
        'skills': {'enabled': enableSkills, 'directory': skillsDirectory},
        'history': {
          'max_rounds': maxHistoryRounds,
          'auto_compact': enableAutoCompact,
        },
        'system_instruction': systemPrompt,
        'workflow': {'config_file': workflowConfigFile},
      };

  String toJson({String model = ''}) => jsonEncode(toMap(model: model));
}

class TokenUsage {
  const TokenUsage({
    this.promptTokens = 0,
    this.completionTokens = 0,
    this.totalTokens = 0,
  });
  final int promptTokens;
  final int completionTokens;
  final int totalTokens;

  factory TokenUsage.fromMap(Map<Object?, Object?> map) => TokenUsage(
        promptTokens: map['promptTokens'] as int? ?? 0,
        completionTokens: map['completionTokens'] as int? ?? 0,
        totalTokens: map['totalTokens'] as int? ?? 0,
      );
}

class QuestionOption {
  const QuestionOption({
    this.label = '',
    this.value = '',
    this.description = '',
  });
  final String label;
  final String value;
  final String description;
  factory QuestionOption.fromMap(Map<Object?, Object?> map) => QuestionOption(
        label: map['label'] as String? ?? '',
        value: map['value'] as String? ?? '',
        description: map['description'] as String? ?? '',
      );
}

class AgentQuestion {
  const AgentQuestion({
    this.header = '',
    this.question = '',
    this.options = const [],
  });
  final String header;
  final String question;
  final List<QuestionOption> options;
  factory AgentQuestion.fromMap(Map<Object?, Object?> map) => AgentQuestion(
        header: map['header'] as String? ?? '',
        question: map['question'] as String? ?? '',
        options: (map['options'] as List<Object?>? ?? const [])
            .map((e) => QuestionOption.fromMap(e as Map<Object?, Object?>))
            .toList(growable: false),
      );
}

class ToolCall {
  const ToolCall({
    this.id = '',
    this.name = '',
    this.input = '',
    this.result = '',
    this.status = ToolCallStatus.succeeded,
    this.errorMessage = '',
  });
  final String id;
  final String name;
  final String input;
  final String result;
  final ToolCallStatus status;
  final String errorMessage;
  factory ToolCall.fromMap(Map<Object?, Object?> map) => ToolCall(
        id: map['id'] as String? ?? '',
        name: map['name'] as String? ?? '',
        input: map['input'] as String? ?? '',
        result: map['result'] as String? ?? '',
        status: _enumByWire(
          ToolCallStatus.values,
          map['status'],
          ToolCallStatus.succeeded,
        ),
        errorMessage: map['errorMessage'] as String? ?? '',
      );
}

class AgentEvent {
  const AgentEvent({
    required this.agentId,
    required this.type,
    this.requestId = 0,
    this.content = '',
    this.progressCategory = ProgressCategory.content,
    this.toolCallId = '',
    this.queryId = '',
    this.question,
    this.toolCall,
    this.usage,
    this.errorCode = ErrorCode.none,
    this.errorMessage = '',
  });
  final String agentId;
  final EventType type;
  final int requestId;
  final String content;
  final ProgressCategory progressCategory;
  final String toolCallId;
  final String queryId;
  final AgentQuestion? question;
  final ToolCall? toolCall;
  final TokenUsage? usage;
  final ErrorCode errorCode;
  final String errorMessage;

  factory AgentEvent.fromMap(Map<Object?, Object?> map) {
    final question = map['question'];
    final toolCall = map['toolCall'];
    final usage = map['usage'];
    return AgentEvent(
      agentId: map['agentId'] as String? ?? '',
      type: _enumByWire(EventType.values, map['type'], EventType.failed),
      requestId: map['requestId'] as int? ?? 0,
      content: map['content'] as String? ?? '',
      progressCategory: _enumByWire(
        ProgressCategory.values,
        map['progressCategory'],
        ProgressCategory.content,
      ),
      toolCallId: map['toolCallId'] as String? ?? '',
      queryId: map['queryId'] as String? ?? '',
      question: question is Map<Object?, Object?>
          ? AgentQuestion.fromMap(question)
          : null,
      toolCall:
          toolCall is Map<Object?, Object?> ? ToolCall.fromMap(toolCall) : null,
      usage: usage is Map<Object?, Object?> ? TokenUsage.fromMap(usage) : null,
      errorCode: _enumByWire(
        ErrorCode.values,
        map['errorCode'],
        ErrorCode.none,
      ),
      errorMessage: map['errorMessage'] as String? ?? '',
    );
  }
}

class AgentAnswer {
  const AgentAnswer({this.text = '', this.selectedValues = const []});
  final String text;
  final List<String> selectedValues;
  Map<String, Object?> toMap() => {
        'text': text,
        'selectedValues': selectedValues,
      };
}

class SdkMessage {
  const SdkMessage({
    required this.type,
    this.subtype = '',
    this.content = '',
    this.toolName = '',
    this.toolUseId = '',
    this.isError = false,
    this.errorMessage = '',
  });
  final String type;
  final String subtype;
  final String content;
  final String toolName;
  final String toolUseId;
  final bool isError;
  final String errorMessage;
}

class QueryResult {
  const QueryResult({
    required this.status,
    this.finalAnswer = '',
    this.errorMessage = '',
    this.tokenUsage = const TokenUsage(),
    this.duration = Duration.zero,
    this.queryId = '',
  });
  final QueryStatus status;
  final String finalAnswer;
  final String errorMessage;
  final TokenUsage tokenUsage;
  final Duration duration;
  final String queryId;
  bool get success => status == QueryStatus.completed;
}
