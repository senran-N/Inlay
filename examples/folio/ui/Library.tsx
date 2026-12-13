// Product components stay editable. Identity, ordering and business rules live in app.tsx.
export type Section = { id: string; label: string; icon: string; count: number };
export type Command = { id: string; label: string; icon: string; run: () => void };

export function Sidebar(p: { brand: string; sections: Section[]; active: string; choose: (id: string) => void; footer: JSX.Element }) {
  return <Col cls="hidden md:flex w-[188px] xl:w-[218px] shrink-0 h-full bg-canvas border-r border-line p-4 gap-6">
    <Row cls="w-full items-center gap-3 px-2 pt-3">
      <Box cls="w-9 h-9 rounded-xl bg-wash-accent items-center justify-center">
        <Icon name="layers" size={22} color="ink-accent" />
      </Box>
      <Text cls="type-heading text-fg">{p.brand}</Text>
    </Row>
    <Col cls="w-full gap-1">
      {p.sections.map(s => <Button key={s.id} id={'nav-' + s.id} variant="ghost" ariaLabel={s.label}
        cls={s.id === p.active ? 'w-full h-10 px-3 bg-wash-accent text-ink-accent' : 'w-full h-10 px-3'} onClick={() => p.choose(s.id)}>
        <Row cls="w-full items-center gap-3">
          <Icon name={s.icon} size={16} />
          <Box cls="flex-1 min-w-0"><Text cls="type-detail truncate">{s.label}</Text></Box>
          <Text cls="type-code">{s.count}</Text>
        </Row>
      </Button>)}
    </Col>
    <Box cls="flex-1 min-h-0" />
    {p.footer}
  </Col>;
}

export function EmptyState(p: { title: string; detail: string; label: string; reset: () => void }) {
  return <Col cls="w-full flex-1 min-h-0 items-center justify-center gap-3 px-4">
    <Icon name="inbox" size={30} color="muted" />
    <Text cls="type-heading">{p.title}</Text>
    <Text cls="type-detail text-secondary">{p.detail}</Text>
    <Button id="reset" onClick={p.reset}>{p.label}</Button>
  </Col>;
}

// A small rich table collapses a secondary column into the title cell. Use
// the virtualized native Table for large datasets. Each record owns one button.
export type RecordRow = { id: string; name: string; meta: string; column: string; mark: JSX.Element; status: JSX.Element };
export function DataTable(p: { rows: RecordRow[]; selected: string; choose: (id: string) => void;
                             headings: string[]; order: string; sort: () => void }) {
  return <Col cls="@container w-full flex-1 min-h-0 gap-1">
    <Row cls="w-full items-center px-3 gap-3">
      <Box cls="flex-1 min-w-0"><Text cls="type-caption text-secondary">{p.headings[0]}</Text></Box>
      <Box cls="hidden @md:flex w-20"><Text cls="type-caption text-secondary">{p.headings[1]}</Text></Box>
      <Button id="sort" size="sm" variant="ghost" icon="chevrons-up-down" cls="w-[88px] type-caption text-secondary" onClick={p.sort}>{p.order}</Button>
    </Row>
    <Scroll id="records" revealKey={p.order} cls="w-full flex-1 min-h-0">
      <Col key={p.order} cls="w-full gap-1 pb-3 pr-2" animateChildren motion="layout">
        {p.rows.map(row => <Row key={row.id} id={'slot-' + row.id} cls="w-full">
          <Button id={'record-' + row.id} variant="ghost" ariaLabel={row.name + ' · ' + row.meta + ' · ' + row.column}
            cls={row.id === p.selected ? 'w-full h-fit px-3 py-3 bg-wash-accent rounded-xl' : 'w-full h-fit px-3 py-3 rounded-xl'}
            onClick={() => p.choose(row.id)}>
            <Row cls="w-full items-center gap-3">
              {row.mark}
              <Col cls="flex-1 min-w-0 gap-1">
                <Text cls="type-detail font-semibold text-fg truncate">{row.name}</Text>
                <Text cls="type-caption text-secondary truncate">{row.meta}</Text>
              </Col>
              <Box cls="hidden @md:flex w-20"><Text cls="type-label text-secondary truncate">{row.column}</Text></Box>
              <Row cls="w-20 justify-end">{row.status}</Row>
            </Row>
          </Button>
        </Row>)}
      </Col>
    </Scroll>
  </Col>;
}

export function Details(p: { opened: boolean; revision: string; back: () => void; backLabel: string;
                             header: JSX.Element; children?: JSX.Element; actions: JSX.Element }) {
  return <Col cls={p.opened ? 'flex-1 min-w-0 lg:flex-none lg:w-[340px] xl:w-[388px] h-full bg-canvas p-5 gap-4' :
                              'hidden lg:flex w-[340px] xl:w-[388px] h-full shrink-0 bg-canvas p-5 gap-4'}>
    <Row cls="w-full items-center gap-3">
      <Button id="back" cls="lg:hidden" icon="arrow-left" variant="ghost" onClick={p.back}>{p.backLabel}</Button>
      {p.header}
    </Row>
    <Scroll id="detail-scroll" cls="flex-1 min-h-0 w-full">
      <Col id="page" revealKey={p.revision} cls="w-full gap-4 pb-4">{p.children}</Col>
    </Scroll>
    <Row cls="w-full gap-2 items-center">{p.actions}</Row>
  </Col>;
}

export function CommandPanel(p: { open: boolean; commands: Command[]; query: string; search: (s: string) => void;
                                index: number; highlight: (i: number) => void; close: () => void }) {
  const results = p.commands.map(item => ({item, hit: fuzzyMatch(p.query.trim(), item.label)}))
    .filter(r => !p.query.trim() || r.hit.matched).sort((a, b) => b.hit.score - a.hit.score);
  const active = Math.min(p.index, results.length - 1);
  const first = Math.max(0, Math.min(active - 2, results.length - 6));
  const run = (c: Command) => { p.close(); c.run(); };
  return <Modal id="commands" open={p.open} headless onClose={p.close} ariaLabel="快速操作" cls="flex-col w-[432px] p-4 gap-2">
    <Row cls="w-full gap-2 items-center">
      <Input id="command-query" cls="flex-1 min-w-0" ariaLabel="搜索操作" leadingIcon="search" value={p.query}
        placeholder="搜索操作或文章" onChange={p.search} onSubmit={() => { if (active >= 0) run(results[active].item); }}
        onKeyDown={e => {
          if (active < 0) return;
          if (e.key === 'ArrowDown') p.highlight((active + 1) % results.length);
          if (e.key === 'ArrowUp') p.highlight((active + results.length - 1) % results.length);
        }} />
      <Button id="dismiss" variant="ghost" icon="x" ariaLabel="关闭命令面板" tooltip="关闭 (Esc)" onClick={p.close} />
    </Row>
    {results.slice(first, first + 6).map(({item}, i) => <Button key={item.id} id={'cmd-' + item.id} variant="ghost" icon={item.icon}
      cls={i + first === active ? 'w-full justify-start bg-wash-accent text-ink-accent' : 'w-full justify-start'} onClick={() => run(item)}>{item.label}</Button>)}
    {!results.length && <Text cls="type-detail text-secondary">没有匹配的操作</Text>}
    <Row cls="w-full gap-2 items-center justify-between">
      <Text cls="type-caption text-secondary">↑ ↓ 选择   Enter 执行   Esc 关闭</Text>
      <Text cls="type-code text-secondary">{(active + 1) + ' / ' + results.length}</Text>
    </Row>
  </Modal>;
}

export function Notice(p: { serial: number; open: boolean; title: string; undo: () => void; close: () => void }) {
  return <Toast id={'notice-' + p.serial} open={p.open} title={p.title} durationMs={5000} position="bottom-center" offsetY={-72}
    variant="success" actionLabel="撤销" onAction={p.undo} onDismiss={p.close} />;
}
