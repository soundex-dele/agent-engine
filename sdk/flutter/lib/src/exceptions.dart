class AgentEngineException implements Exception {
  const AgentEngineException(this.message, {this.code = 'agent_engine_error'});

  final String code;
  final String message;

  @override
  String toString() => 'AgentEngineException($code): $message';
}

class MissingApiKeyException extends AgentEngineException {
  const MissingApiKeyException(super.message) : super(code: 'missing_api_key');
}

class ConfigValidationException extends AgentEngineException {
  const ConfigValidationException(super.message)
      : super(code: 'configuration_error');
}

class EngineStoppedException extends AgentEngineException {
  const EngineStoppedException(super.message) : super(code: 'stopped');
}
