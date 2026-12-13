const notes = [
  { title: "walk", color: "#40866B" },
  { title: "reading", color: "#AF7951" },
  { title: "studio", color: "#657BC4" },
];

// A working preview: every preference affects these rows before Save.
export function NotePreview(p: { name: string; page: string; compact: boolean; previews: boolean; counts: boolean }) {
  const visible = notes.slice(0, p.page === "today" ? 1 : p.page === "inbox" ? 2 : 3);
  return (
    <Col cls="w-full gap-3">
      <Row cls="w-full items-center gap-2 pb-2 border-b border-line">
        <Icon name="folder" size={17} cls="text-accent" />
        <Text cls="text-base font-semibold text-fg">{t("live")}</Text>
      </Row>
      <Row cls="w-full items-center gap-2 pt-1">
        <Text cls="flex-1 min-w-0 type-label text-muted" ellipsis wrap={false}>{p.name.trim() || t("fallback")}</Text>
        <Text cls="type-label text-fg">{t(p.page)}</Text>
        {p.counts && <Text cls="text-sm text-muted">{visible.length}</Text>}
      </Row>
      <Col cls="w-full">
        {visible.map(item => (
          <Row key={item.title} cls={p.compact ? "w-full gap-2 py-2 border-t border-line" : "w-full gap-2 py-4 border-t border-line"}>
            <Box cls="w-2 h-2 mt-1 rounded-full" bg={item.color} />
            <Col cls="flex-1 min-w-0 gap-1">
              <Text cls="type-label text-fg">{t(item.title)}</Text>
              {p.previews && <Text cls="type-caption text-muted">{t(item.title + "Body")}</Text>}
            </Col>
          </Row>
        ))}
      </Col>
    </Col>
  );
}
