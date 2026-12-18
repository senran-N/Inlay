import { QueueGuide } from './components/QueueGuide';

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
  { key: 'id',      title: 'ID',      width: 82, fixed: true },
  { key: 'title',   title: 'Work Item', minWidth: 200 },
  { key: 'owner',   title: 'Area',    width: 96 },
  { key: 'status',  title: 'Status',  width: 88, align: 'right' as const }
];

const STATUS_ORDER = ['Queued', 'In Review', 'Ready'];
function nextStatusOf(item: TaskItem) {
  return STATUS_ORDER[(STATUS_ORDER.indexOf(item.status) + 1) % STATUS_ORDER.length];
}

function readStoredTab(): number {
  const raw = localStorage.getItem('inlay.starter.tab');
  const n = raw ? Number(raw) : 0;
  return n >= 0 && n <= 2 ? n : 0;
}

export function render() {
  const [tab, setTab] = useState<number>(readStoredTab);
  const [query, setQuery] = useState<string>(() => localStorage.getItem('inlay.starter.filter') || '');
  const [showGuide, setShowGuide] = useState(false);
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
    let nextNum = 130 + tasks.length;
    while (tasks.some(task => task.id === 'INL-' + nextNum)) nextNum++;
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
    const nextStatus = nextStatusOf(target);
    setTasks((prev: TaskItem[]) =>
      prev.map((t: TaskItem) => (t.id === target.id ? { ...t, status: nextStatus } : t))
    );
  };

  const selected = filtered[selectedRow] || null;

  return (
    <Col cls="w-full h-full bg-surface">
      <Row cls="w-full h-12 px-5 items-center justify-between bg-surface border-b border-line">
        <Row cls="hidden sm:flex items-center gap-3">
          <Text cls="text-sm font-semibold text-primary">Inlay Workspace</Text>
        </Row>
        <Tabs
          id="workspace-tabs"
          items={['Overview', 'Host Doc', 'Editor']}
          active={tab}
          variant="underline"
          fontSize={13}
          onChange={onTabChange}
        />
      </Row>

      {tab === 0 ? (
        <Col cls="w-full flex-1 min-h-0 px-4 md:px-6 pt-5 pb-4 gap-4">
          <Row cls="w-full items-center gap-3">
            <Col cls="flex-1 min-w-0 gap-1">
              <Text cls="hidden lg:flex type-title text-fg">Work queue</Text>
              <Text cls="lg:hidden type-title text-fg">{showGuide ? 'Developer guide' : 'Work queue'}</Text>
              <Text cls="text-sm text-muted">{query ? `${filtered.length} of ${tasks.length} work items` : `${readyCount} ready · ${tasks.length} work items`}</Text>
            </Col>
            <Button id="guide-toggle" variant="ghost" cls="lg:hidden text-accent" onClick={() => setShowGuide(!showGuide)}>
              {showGuide ? 'Back to queue' : 'Guide'}
            </Button>
          </Row>
          <Row cls="w-full flex-1 min-h-0 gap-8">
            <Col cls={showGuide ? 'hidden lg:flex @container flex-1 min-w-0 h-full gap-3' : '@container flex-1 min-w-0 h-full gap-3'}>
              <Row cls="w-full gap-3 items-center">
                <Input id="task-filter" ariaLabel="Filter tasks" leadingIcon="search" value={query}
                  placeholder="Filter tasks..." cls="flex-1 min-w-0" onChange={onFilterChange} />
                <Button id="add-task-btn" variant="primary" icon="plus" onClick={addTask}>New item</Button>
              </Row>
              <Col cls="hidden @md:flex w-full flex-1 min-h-0">
                <Table id="tasks-table" cls="w-full h-full" borderWidth={0} radius={0} columns={COLUMNS} rows={filtered}
                  headerHeight={36} rowHeight={38} cellPaddingX={12} fontSize={13}
                  selectedRow={selectedRow} onRowClick={(e: { row: number }) => setSelectedRow(e.row)} />
              </Col>
              <Scroll cls="@md:hidden w-full flex-1 min-h-0">
                <Col cls="w-full gap-1">
                  {filtered.map((item, i) => (
                    <Button key={item.id} variant="ghost" id={`item-${item.id}`} onClick={() => setSelectedRow(i)}
                      cls={i === selectedRow ? 'w-full h-fit px-2 py-3 bg-selected' : 'w-full h-fit px-2 py-3'}>
                      <Col cls="w-full gap-1">
                        <Text cls="type-label">{item.title}</Text>
                        <Text cls="type-caption text-muted">{`${item.id} · ${item.owner} · ${item.status}`}</Text>
                      </Col>
                    </Button>
                  ))}
                </Col>
              </Scroll>
              <Row cls="w-full gap-3 pt-3 border-t border-line items-center">
                <Box cls="flex-1 min-w-0">
                  <Text cls="type-caption text-muted truncate">{selected ? `${selected.id} · ${selected.status}` : 'No matching items'}</Text>
                </Box>
                <Button id="cycle-status-btn" disabled={!selected} size="sm" onClick={cycleStatus}
                  tooltip={selected ? 'Move ' + selected.id + ' to ' + nextStatusOf(selected) : 'Select a work item'}>
                  Advance status
                </Button>
              </Row>
            </Col>
            <QueueGuide open={showGuide} note={note} change={onNoteChange} />
          </Row>
        </Col>
      ) : (
        <Col cls="w-full flex-1 min-h-0 px-4 md:px-6 py-5 gap-4">
          <Row cls="w-full items-center gap-4">
            <Text cls="type-heading">{tab === 1 ? 'Host document' : 'Code editor'}</Text>
            <Text cls="hidden md:flex type-code text-muted">{tab === 1 ? 'document="doc"' : 'buffer="editor"'}</Text>
          </Row>
          <Box cls="w-full flex-1 min-h-0">
            {tab === 1 ? <Doc id="host-doc-view" document="doc" cls="w-full h-full" fontSize={14} /> :
              <CodeEditor id="host-code-editor" buffer="editor" language="typescript" cls="w-full h-full" fontSize={13} lineNumbers />}
          </Box>
        </Col>
      )}
    </Col>
  );
}
