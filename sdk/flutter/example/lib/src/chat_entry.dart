enum ChatEntryKind { user, assistant, thinking, tool, system, error }

class ChatEntry {
  const ChatEntry({
    required this.id,
    required this.kind,
    required this.content,
    this.title = '',
    this.isError = false,
  });

  final int id;
  final ChatEntryKind kind;
  final String title;
  final String content;
  final bool isError;

  ChatEntry copyWith({String? content, String? title, bool? isError}) {
    return ChatEntry(
      id: id,
      kind: kind,
      title: title ?? this.title,
      content: content ?? this.content,
      isError: isError ?? this.isError,
    );
  }
}
