import { MetricCard } from './components/MetricCard';

interface TaskItem {
  id: string;
  title: string;
  owner: string;
  status: string;
}

const INITIAL_TASKS: TaskItem[] = [
  { id: 'INL-104', title: 'Transactional HMR staging for multi-file TSX', owner: 'core-ui', status: 'Ready' },
  { id: 'INL-108', title: 'Single-pass stem-darkened R8 glyph atlas',    owner: 'etch-gpu', status: 'Ready' },
  { id: 'INL-112', title: 'Zero-Node TypeScript erasure + ESM loader',   owner: 'runtime', status: 'Ready' },
  { id: 'INL-119', title: 'Declarative F12 node inspector overlay',      owner: 'devtools', status: 'In Review' },
  { id: 'INL-124', title: 'Disk-backed localStorage JSON persistence',   owner: 'host-cli', status: 'Ready' },
  { id: 'INL-129', title: 'Native GFM Markdown & code editor bridges',   owner: 'documents', status: 'Queued' },
  { id: 'INL-133', title: 'Keyed memo() native POD subtree splicing',    owner: 'reconcile', status: 'Ready' },
  { id: 'INL-137', title: 'Unfocused editor file-watcher wakeups',       owner: 'host-cli', status: 'Ready' },
  { id: 'INL-141', title: 'Auto-synced .inlay/inlay-env.d.ts export',    owner: 'tooling', status: 'Ready' },
  { id: 'INL-146', title: 'Dual-backend D3D12 & Vulkan visual parity',   owner: 'etch-gpu', status: 'In Review' }
];

const COLUMNS = [
  { key: 'id',      title: 'ID',      width: 82 },
  { key: 'title',   title: 'Work Item', minWidth: 200 },
  { key: 'owner',   title: 'Area',    width: 96 },
  { key: 'status',  title: 'Status',  width: 88, align: 'right' as const }
];

const OVERVIEW_DOC = [
  '## Quick Workflow',
  '',
  'Edit `app.tsx` or `components/MetricCard.tsx` and save. **`inlay-dev`** reloads changed modules transactionally while preserving live state.',
  '',
  '> [!NOTE]',
  '> Press **F12** to toggle the Declarative Node Inspector, **Ctrl+Shift+C** to pick nodes, and **Ctrl+Shift+L** to switch themes.',
  '',
  '| Shortcut | Action |',
  '| --- | --- |',
  '| `F12` | Toggle Inspector overlay |',
  '| `Ctrl+Shift+C` | Pick hovered node |',
  '| `Ctrl+Shift+L` | Switch Dark / Light |',
  '| `Ctrl+R` / `F5` | Force reload project |',
  '| `F11` | Toggle 32 px dev bar |'
].join('\n');

const STATUS_ORDER = ['Queued', 'In Review', 'Ready'];

function readStoredTab(): number {
  const raw = localStorage.getItem('inlay.starter.tab');
  const n = raw ? Number(raw) : 0;
  return n >= 0 && n <= 2 ? n : 0;
}

export function render() {
  const [tab, setTab] = useState<number>(readStoredTab);
  const [query, setQuery] = useState<string>(() => localStorage.getItem('inlay.starter.filter') || '');
  const [tasks, setTasks] = useState<TaskItem[]>(INITIAL_TASKS);
  const [selectedRow, setSelectedRow] = useState<number>(0);
  const [note, setNote] = useState<string>(() => localStorage.getItem('inlay.starter.note') || 'Verify Light & Dark parity before release.');

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    if (!q) return tasks;
    return tasks.filter(
      (t: TaskItem) =>
        t.id.toLowerCase().includes(q) ||
        t.title.toLowerCase().includes(q) ||
        t.owner.toLowerCase().includes(q) ||
        t.status.toLowerCase().includes(q)
    );
  }, [tasks, query]);

  const readyCount = useMemo(
    () => tasks.filter((t: TaskItem) => t.status === 'Ready').length,
    [tasks]
  );

  const onTabChange = (next: number) => {
    setTab(next);
    localStorage.setItem('inlay.starter.tab', String(next));
  };

  const onFilterChange = (val: string) => {
    setQuery(val);
    setSelectedRow(0);
    localStorage.setItem('inlay.starter.filter', val);
  };

  const onNoteChange = (val: string) => {
    setNote(val);
    localStorage.setItem('inlay.starter.note', val);
  };

  const addTask = () => {
    const nextNum = 130 + tasks.length;
    const item: TaskItem = {
      id: 'INL-' + String(nextNum),
      title: 'Prototype view #' + String(tasks.length + 1),
      owner: 'app',
      status: 'Queued'
    };
    setTasks((prev: TaskItem[]) => [item, ...prev]);
    setSelectedRow(0);
  };

  const cycleStatus = () => {
    const target = filtered[selectedRow];
    if (!target) return;
    const idx = STATUS_ORDER.indexOf(target.status);
    const nextStatus = STATUS_ORDER[(idx + 1) % STATUS_ORDER.length];
    setTasks((prev: TaskItem[]) =>
      prev.map((t: TaskItem) => (t.id === target.id ? { ...t, status: nextStatus } : t))
    );
  };

  const selected = filtered[selectedRow] || null;

  return (
    <Col cls="w-full h-full bg-canvas">
      <Row cls="w-full h-12 px-5 items-center justify-between bg-surface border-b border-line">
        <Row cls="items-center gap-3">
          <Text cls="text-sm font-semibold text-primary">Inlay Workspace</Text>
          <Text cls="text-xs font-mono text-muted">app.tsx · native tsx</Text>
        </Row>
        <Tabs
          id="workspace-tabs"
          items={['Overview', 'Host Doc', 'Editor']}
          active={tab}
          fontSize={12}
          onChange={onTabChange}
        />
      </Row>

      {tab === 0 ? (
        <Col cls="w-full flex-1 min-h-0 p-5 gap-4 overflow-hidden">
          <Row cls="w-full gap-3">
            <MetricCard label="RENDER ENGINE" value="Etch GPU" hint="Single-pass SDF + R8 atlas" />
            <MetricCard label="RELOAD" value="On save" hint="Local TSX watcher" accent />
            <MetricCard label="INSPECTOR" value="F12" hint="Inspect native nodes" />
            <MetricCard
              label="WORK ITEMS"
              value={String(filtered.length) + ' / ' + String(tasks.length)}
              hint={String(readyCount) + ' verified ready'}
            />
          </Row>

          <Row cls="w-full flex-1 min-h-0 gap-4">
            <Col cls="flex-1 min-w-0 h-full bg-surface border border-subtle rounded-lg overflow-hidden">
              <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
                <Row cls="items-center gap-2">
                  <Text cls="text-xs font-semibold text-primary">Work Queue</Text>
                  <Text cls="text-2xs font-mono tabular-nums text-muted">
                    {String(filtered.length) + ' rows'}
                  </Text>
                </Row>
                <Row cls="items-center gap-2">
                  <Input
                    id="task-filter"
                    value={query}
                    placeholder="Filter tasks..."
                    width={210}
                    height={28}
                    fontSize={12}
                    onChange={onFilterChange}
                  />
                  <Button
                    id="add-task-btn"
                    variant="primary"
                    cls="h-7 px-3 rounded-md text-xs"
                    onClick={addTask}
                  >
                    + New Item
                  </Button>
                </Row>
              </Row>

              <Col cls="w-full flex-1 min-h-0 p-3">
                <Table
                  id="tasks-table"
                  cls="w-full h-full"
                  columns={COLUMNS}
                  rows={filtered}
                  headerHeight={32}
                  rowHeight={32}
                  cellPaddingX={12}
                  fontSize={12.5}
                  selectedRow={selectedRow}
                  onRowClick={(e: { row: number }) => setSelectedRow(e.row)}
                />
              </Col>

              <Row cls="w-full px-4 py-2 items-center justify-between border-t border-line bg-elevated">
                <Text cls="text-xs font-mono text-muted truncate">
                  {selected
                    ? selected.id + ' · ' + selected.title + ' [' + selected.status + ']'
                    : 'No matching items'}
                </Text>
                <Button
                  id="cycle-status-btn"
                  variant="default"
                  cls="h-6 px-2.5 rounded-sm text-xs"
                  onClick={cycleStatus}
                >
                  Advance Status
                </Button>
              </Row>
            </Col>

            <Col cls="w-[388px] shrink-0 h-full bg-surface border border-subtle rounded-lg overflow-hidden">
              <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
                <Text cls="text-xs font-semibold text-primary">Developer Guide</Text>
                <Text cls="text-2xs font-mono text-muted">inlay_doc · GFM</Text>
              </Row>
              <Col cls="w-full flex-1 min-h-0 px-4 py-3 scroll-y">
                <Doc id="starter-doc" autoHeight fontSize={13} markdown={OVERVIEW_DOC} />
              </Col>
              <Row cls="w-full px-4 py-2.5 gap-2 items-center border-t border-line bg-elevated">
                <Text cls="text-2xs font-mono text-muted shrink-0">NOTE</Text>
                <Input
                  id="persisted-note"
                  value={note}
                  placeholder="Saved in .inlay/storage.json"
                  cls="flex-1"
                  height={26}
                  fontSize={12}
                  onChange={onNoteChange}
                />
              </Row>
            </Col>
          </Row>
        </Col>
      ) : tab === 1 ? (
        <Col cls="w-full flex-1 min-h-0 p-5 gap-3">
          <Col cls="w-full flex-1 min-h-0 bg-surface border border-subtle rounded-lg overflow-hidden">
            <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
              <Text cls="text-xs font-semibold text-primary">Host-Bound Document</Text>
              <Text cls="text-2xs font-mono text-muted">{'<Doc document="doc" />'}</Text>
            </Row>
            <Col cls="w-full flex-1 min-h-0 p-4">
              <Doc id="host-doc-view" document="doc" cls="w-full h-full" fontSize={14} />
            </Col>
          </Col>
        </Col>
      ) : (
        <Col cls="w-full flex-1 min-h-0 p-5 gap-3">
          <Col cls="w-full flex-1 min-h-0 bg-surface border border-subtle rounded-lg overflow-hidden">
            <Row cls="w-full px-4 py-2.5 items-center justify-between border-b border-line">
              <Text cls="text-xs font-semibold text-primary">Native Code Editor</Text>
              <Text cls="text-2xs font-mono text-muted">{'<CodeEditor buffer="editor" />'}</Text>
            </Row>
            <Col cls="w-full flex-1 min-h-0 p-3">
              <CodeEditor
                id="host-code-editor"
                buffer="editor"
                language="typescript"
                cls="w-full h-full"
                fontSize={13}
                lineNumbers
              />
            </Col>
          </Col>
        </Col>
      )}
    </Col>
  );
}
