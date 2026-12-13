// A page owns scrolling and the reading width. Use a single instance of each
// field across breakpoints so controls keep their ID, focus and draft value.
export function SettingsPage(p: { title: string; detail: string; action?: JSX.Element; footer: JSX.Element; preview?: JSX.Element; children?: JSX.Element }) {
  return (
    <Col cls="w-full h-full bg-surface items-center px-5 md:px-10">
      <Col cls={p.preview ? "w-full max-w-[720px] lg:max-w-[1056px] h-full" : "w-full max-w-[720px] h-full"}>
        <Col cls="w-full pt-6 md:pt-10 pb-5 gap-2">
          <Row cls="w-full items-center gap-2">
            <Box cls="flex-1 min-w-0"><Text cls="type-title md:text-3xl text-fg">{p.title}</Text></Box>
            {p.action}
          </Row>
          <Text cls="text-sm text-muted">{p.detail}</Text>
        </Col>
        <Scroll id="settings-body" cls="w-full flex-1 min-h-0">
          <Box cls="w-full flex-col lg:flex-row gap-6 lg:gap-12 pb-6 pr-3">
            <Col cls="@container w-full lg:w-fit lg:flex-1 min-w-0 gap-6">{p.children}</Col>
            {p.preview && <Col cls="w-full lg:w-[304px] shrink-0">{p.preview}</Col>}
          </Box>
        </Scroll>
        <Box cls="w-full py-4 border-t border-line">{p.footer}</Box>
      </Col>
    </Col>
  );
}

export function Section(p: { title: string; icon: string; children?: JSX.Element }) {
  return (
    <Col cls="w-full gap-4">
      <Row cls="w-full items-center gap-2 pb-2 border-b border-line">
        <Icon name={p.icon} size={17} cls="text-accent" />
        <Text cls="text-base font-semibold text-fg">{p.title}</Text>
      </Row>
      {p.children}
    </Col>
  );
}

// The label column is shared; notes and validation stay in the control column.
export function Field(p: { label: string; hint?: string; error?: string; children?: JSX.Element }) {
  const note = p.error || p.hint;
  return (
    <Box cls="w-full flex-col @md:flex-row gap-2 @md:gap-6">
      <Col cls="w-full @md:w-[188px] @md:pt-2">
        <Text cls="type-label text-fg">{p.label}</Text>
      </Col>
      <Col cls="w-full @md:w-fit @md:flex-1 min-w-0 gap-1">
        {p.children}
        {note && <Text cls={p.error ? "type-caption text-danger" : "type-caption text-muted"}>{note}</Text>}
      </Col>
    </Box>
  );
}

// Short trailing controls retain their target even when the caption wraps.
export function Preference(p: { title: string; detail: string; children?: JSX.Element }) {
  return (
    <Row cls="w-full gap-5 items-center">
      <Col cls="flex-1 min-w-0 gap-1">
        <Text cls="type-label text-fg">{p.title}</Text>
        <Text cls="type-caption text-muted">{p.detail}</Text>
      </Col>
      <Box cls="w-12 justify-center items-center">{p.children}</Box>
    </Row>
  );
}
