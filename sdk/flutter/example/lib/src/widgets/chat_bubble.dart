import 'package:flutter/material.dart';

import '../chat_entry.dart';

class ChatBubble extends StatelessWidget {
  const ChatBubble({super.key, required this.entry});

  final ChatEntry entry;

  @override
  Widget build(BuildContext context) {
    if (entry.kind == ChatEntryKind.system ||
        entry.kind == ChatEntryKind.error) {
      return _Notice(entry: entry);
    }
    if (entry.kind == ChatEntryKind.tool) {
      return _ToolCard(entry: entry);
    }

    final user = entry.kind == ChatEntryKind.user;
    final colors = Theme.of(context).colorScheme;
    return Align(
      alignment: user ? Alignment.centerRight : Alignment.centerLeft,
      child: Container(
        constraints: const BoxConstraints(maxWidth: 760),
        margin: const EdgeInsets.only(bottom: 16),
        padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 13),
        decoration: BoxDecoration(
          color: user ? colors.primary : colors.surfaceContainerHighest,
          borderRadius: BorderRadius.only(
            topLeft: const Radius.circular(18),
            topRight: const Radius.circular(18),
            bottomLeft: Radius.circular(user ? 18 : 4),
            bottomRight: Radius.circular(user ? 4 : 18),
          ),
        ),
        child: entry.content.isEmpty
            ? const SizedBox(
                width: 42,
                child: LinearProgressIndicator(
                  borderRadius: BorderRadius.all(Radius.circular(4)),
                ),
              )
            : Text(
                entry.content,
                style: TextStyle(
                  color: user ? colors.onPrimary : colors.onSurfaceVariant,
                  height: 1.5,
                ),
              ),
      ),
    );
  }
}

class _Notice extends StatelessWidget {
  const _Notice({required this.entry});

  final ChatEntry entry;

  @override
  Widget build(BuildContext context) {
    final error = entry.kind == ChatEntryKind.error || entry.isError;
    final colors = Theme.of(context).colorScheme;
    return Container(
      constraints: const BoxConstraints(maxWidth: 820),
      margin: const EdgeInsets.only(bottom: 16),
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        color: error ? colors.errorContainer : colors.secondaryContainer,
        borderRadius: BorderRadius.circular(14),
      ),
      child: Row(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Icon(error ? Icons.error_outline : Icons.info_outline, size: 20),
          const SizedBox(width: 10),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                if (entry.title.isNotEmpty)
                  Text(
                    entry.title,
                    style: const TextStyle(fontWeight: FontWeight.w700),
                  ),
                if (entry.title.isNotEmpty) const SizedBox(height: 3),
                Text(entry.content),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

class _ToolCard extends StatelessWidget {
  const _ToolCard({required this.entry});

  final ChatEntry entry;

  @override
  Widget build(BuildContext context) {
    final colors = Theme.of(context).colorScheme;
    return Container(
      constraints: const BoxConstraints(maxWidth: 820),
      margin: const EdgeInsets.only(bottom: 12),
      decoration: BoxDecoration(
        color: colors.surfaceContainerLow,
        border: Border.all(color: colors.outlineVariant),
        borderRadius: BorderRadius.circular(12),
      ),
      child: ExpansionTile(
        leading: Icon(
          entry.isError ? Icons.build_circle_outlined : Icons.build_outlined,
          color: entry.isError ? colors.error : colors.primary,
        ),
        title: Text(
          entry.title,
          style: const TextStyle(fontWeight: FontWeight.w600),
        ),
        childrenPadding: const EdgeInsets.fromLTRB(16, 0, 16, 16),
        expandedCrossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Container(
            padding: const EdgeInsets.all(12),
            decoration: BoxDecoration(
              color: colors.surfaceContainerHighest,
              borderRadius: BorderRadius.circular(8),
            ),
            child: Text(
              entry.content.isEmpty ? '无输出' : entry.content,
              style: const TextStyle(fontFamily: 'monospace', height: 1.4),
            ),
          ),
        ],
      ),
    );
  }
}
