import 'package:flutter/services.dart';

import 'exceptions.dart';

abstract class AgentEnginePlatform {
  static AgentEnginePlatform instance = MethodChannelAgentEngine();

  Stream<Map<Object?, Object?>> get events;
  Future<Map<Object?, Object?>> invoke(
    String method, [
    Map<String, Object?>? arguments,
  ]);
}

class MethodChannelAgentEngine extends AgentEnginePlatform {
  static const methodChannel = MethodChannel('graphflow_agent_engine/methods');
  static const eventChannel = EventChannel('graphflow_agent_engine/events');

  late final Stream<Map<Object?, Object?>> _events = eventChannel
      .receiveBroadcastStream()
      .map((value) => value as Map<Object?, Object?>);

  @override
  Stream<Map<Object?, Object?>> get events => _events;

  @override
  Future<Map<Object?, Object?>> invoke(
    String method, [
    Map<String, Object?>? arguments,
  ]) async {
    try {
      final result = await methodChannel.invokeMethod<Object?>(
        method,
        arguments,
      );
      return result is Map<Object?, Object?> ? result : const {};
    } on PlatformException catch (error) {
      throw AgentEngineException(
        error.message ?? 'Native Agent Engine call failed',
        code: error.code,
      );
    }
  }
}
