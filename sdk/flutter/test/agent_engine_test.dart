import 'dart:async';

import 'package:flutter_test/flutter_test.dart';
import 'package:graphflow_agent_engine/graphflow_agent_engine.dart';
import 'package:graphflow_agent_engine/src/platform.dart';

class FakePlatform extends AgentEnginePlatform {
  final controller = StreamController<Map<Object?, Object?>>.broadcast();
  final calls = <String>[];

  @override
  Stream<Map<Object?, Object?>> get events => controller.stream;

  @override
  Future<Map<Object?, Object?>> invoke(
    String method, [
    Map<String, Object?>? arguments,
  ]) async {
    calls.add(method);
    switch (method) {
      case 'createAgent':
        return {'status': 'accepted', 'agentId': 'agent-1', 'errorMessage': ''};
      case 'submit':
        scheduleMicrotask(() {
          controller.add({
            'agentId': 'agent-1',
            'type': 'progress',
            'content': 'thinking',
            'progressCategory': 'thinking',
          });
          controller.add({
            'agentId': 'agent-1',
            'type': 'completed',
            'content': 'done',
            'requestId': 7,
            'usage': {
              'promptTokens': 2,
              'completionTokens': 1,
              'totalTokens': 3,
            },
          });
        });
        return {'status': 'accepted', 'errorMessage': ''};
      case 'destroyAgent':
      case 'resume':
      case 'cancel':
      case 'stop':
        return {'status': 'accepted', 'errorMessage': ''};
      default:
        return {};
    }
  }
}

void main() {
  test('EngineConfig matches native JSON shape', () {
    final map = const EngineConfig(
      fakeProvider: true,
      llmModel: 'fake-model',
      timeoutSeconds: 12,
    ).toMap();
    expect(map['fake_provider'], isTrue);
    expect((map['openai'] as Map)['model'], 'fake-model');
    expect((map['agent'] as Map)['timeout_ms'], 12000);
    expect((map['history'] as Map)['auto_compact'], isTrue);
  });

  test('AgentEngine converts native events into a query result', () async {
    final platform = FakePlatform();
    final messages = <SdkMessage>[];
    final engine = await AgentEngine.create(
      const EngineConfig(fakeProvider: true),
      platform: platform,
    );
    engine.onMessage = messages.add;

    final result = await engine.query('hello');

    expect(result.status, QueryStatus.completed);
    expect(result.finalAnswer, 'done');
    expect(result.tokenUsage.totalTokens, 3);
    expect(messages.single.subtype, 'thinking');
    expect(engine.messages.first.type, 'user');
    await engine.close();
    await platform.controller.close();
  });
}
