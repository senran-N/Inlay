const guide = [
  'Edit `app.tsx` or `components/QueueGuide.tsx` and save to reload the workspace. Your filter, selected row and draft stay in place.',
  '',
  '**Keyboard shortcuts**',
  '',
  '- `F12`  Inspect the layout',
  '- `Ctrl+Shift+C`  Pick a node',
  '- `Ctrl+Shift+L`  Switch theme',
  '- `Ctrl+R`  Reload the project',
  '- `F11`  Toggle developer tools'
].join('\n');

export function QueueGuide(p: { open: boolean; note: string; change: (value: string) => void }) {
  return (
    <Col cls={p.open ? 'w-full lg:w-[316px] shrink-0 h-full gap-3' : 'hidden lg:flex w-[316px] shrink-0 h-full gap-3'}>
      <Text cls="hidden lg:flex type-heading">Developer guide</Text>
      <Scroll cls="w-full flex-1 min-h-0 pr-2">
        <Doc id="starter-doc" autoHeight fontSize={14} markdown={guide} />
      </Scroll>
      <Text cls="type-label text-secondary">Workspace note</Text>
      <Input id="persisted-note" ariaLabel="Workspace note" value={p.note} placeholder="Add a note..."
        cls="w-full" onChange={p.change} />
    </Col>
  );
}
