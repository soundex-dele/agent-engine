import 'dart:ui';

import 'package:flutter_test/flutter_test.dart';
import 'package:graphflow_agent_engine_example/src/agent_chat_app.dart';

void main() {
  testWidgets('renders the Agent Studio shell', (tester) async {
    tester.view.devicePixelRatio = 1;
    tester.view.physicalSize = const Size(1200, 800);
    addTearDown(tester.view.resetDevicePixelRatio);
    addTearDown(tester.view.resetPhysicalSize);
    await tester.pumpWidget(const AgentChatApp());

    expect(find.text('GraphFlow Agent Studio'), findsOneWidget);
    expect(find.text('Agent 配置'), findsOneWidget);
    expect(find.text('初始化 Agent'), findsOneWidget);
    expect(find.textContaining('settings.json'), findsWidgets);
  });
}
