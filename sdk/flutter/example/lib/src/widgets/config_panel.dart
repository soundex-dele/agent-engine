import 'package:flutter/material.dart';

class ConfigPanel extends StatelessWidget {
  const ConfigPanel({
    super.key,
    required this.apiKeyController,
    required this.baseUrlController,
    required this.modelController,
    required this.workflowController,
    required this.systemPromptController,
    required this.provider,
    required this.enableSkills,
    required this.enableStreaming,
    required this.settingsPath,
    required this.connected,
    required this.busy,
    required this.onProviderChanged,
    required this.onSkillsChanged,
    required this.onStreamingChanged,
    required this.onConnect,
  });

  final TextEditingController apiKeyController;
  final TextEditingController baseUrlController;
  final TextEditingController modelController;
  final TextEditingController workflowController;
  final TextEditingController systemPromptController;
  final String provider;
  final bool enableSkills;
  final bool enableStreaming;
  final String settingsPath;
  final bool connected;
  final bool busy;
  final ValueChanged<String> onProviderChanged;
  final ValueChanged<bool> onSkillsChanged;
  final ValueChanged<bool> onStreamingChanged;
  final VoidCallback onConnect;

  @override
  Widget build(BuildContext context) {
    final colors = Theme.of(context).colorScheme;
    return Material(
      color: colors.surfaceContainerLow,
      child: Column(
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(20, 24, 20, 16),
            child: Row(
              children: [
                Icon(Icons.tune_rounded, color: colors.primary),
                const SizedBox(width: 10),
                Text(
                  'Agent 配置',
                  style: Theme.of(context).textTheme.titleMedium?.copyWith(
                    fontWeight: FontWeight.w700,
                  ),
                ),
              ],
            ),
          ),
          const Divider(height: 1),
          Expanded(
            child: ListView(
              padding: const EdgeInsets.all(20),
              children: [
                DropdownButtonFormField<String>(
                  key: ValueKey(provider),
                  initialValue: provider,
                  decoration: const InputDecoration(
                    labelText: 'Provider',
                    prefixIcon: Icon(Icons.cloud_outlined),
                  ),
                  items: const [
                    DropdownMenuItem(value: 'fake', child: Text('Fake（离线）')),
                    DropdownMenuItem(value: 'openai', child: Text('OpenAI 兼容')),
                    DropdownMenuItem(
                      value: 'anthropic',
                      child: Text('Anthropic'),
                    ),
                  ],
                  onChanged: busy
                      ? null
                      : (value) {
                          if (value != null) onProviderChanged(value);
                        },
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: modelController,
                  enabled: !busy,
                  decoration: const InputDecoration(
                    labelText: '模型',
                    hintText: 'gpt-4.1',
                    prefixIcon: Icon(Icons.psychology_outlined),
                  ),
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: apiKeyController,
                  enabled: !busy && provider != 'fake',
                  obscureText: true,
                  decoration: const InputDecoration(
                    labelText: 'API Key',
                    prefixIcon: Icon(Icons.key_outlined),
                  ),
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: baseUrlController,
                  enabled: !busy && provider != 'fake',
                  decoration: const InputDecoration(
                    labelText: 'Base URL（可选）',
                    prefixIcon: Icon(Icons.link_outlined),
                  ),
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: workflowController,
                  enabled: !busy,
                  decoration: const InputDecoration(
                    labelText: 'Workflow JSON',
                    prefixIcon: Icon(Icons.account_tree_outlined),
                  ),
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: systemPromptController,
                  enabled: !busy,
                  minLines: 3,
                  maxLines: 6,
                  decoration: const InputDecoration(
                    labelText: 'System Prompt',
                    alignLabelWithHint: true,
                  ),
                ),
                const SizedBox(height: 6),
                SwitchListTile.adaptive(
                  contentPadding: EdgeInsets.zero,
                  title: const Text('Streaming'),
                  subtitle: const Text('接收流式进度事件'),
                  value: enableStreaming,
                  onChanged: busy ? null : onStreamingChanged,
                ),
                SwitchListTile.adaptive(
                  contentPadding: EdgeInsets.zero,
                  title: const Text('启用 Skills'),
                  subtitle: const Text('加载 GraphFlow 技能目录'),
                  value: enableSkills,
                  onChanged: busy ? null : onSkillsChanged,
                ),
                const SizedBox(height: 12),
                Text(
                  '配置文件\n$settingsPath',
                  style: Theme.of(context).textTheme.bodySmall,
                ),
              ],
            ),
          ),
          Padding(
            padding: const EdgeInsets.all(20),
            child: SizedBox(
              width: double.infinity,
              child: FilledButton.icon(
                onPressed: busy ? null : onConnect,
                icon: busy
                    ? const SizedBox.square(
                        dimension: 16,
                        child: CircularProgressIndicator(strokeWidth: 2),
                      )
                    : Icon(
                        connected ? Icons.refresh : Icons.power_settings_new,
                      ),
                label: Text(connected ? '应用配置并重连' : '初始化 Agent'),
              ),
            ),
          ),
        ],
      ),
    );
  }
}
