interface Task {
  id: number;
  title: string;
  done: boolean;
}

type Filter = "all" | "active" | "done";

const INITIAL_TASKS: Task[] = [
  { id: 1, title: "Install inlay-dev CLI", done: true },
  { id: 2, title: "Run headless inlay-dev test", done: false },
  { id: 3, title: "Package standalone desktop app", done: false },
];

export function render() {
  const [tasks, setTasks] = useState<Task[]>(INITIAL_TASKS);
  const [draft, setDraft] = useState("");
  const [filter, setFilter] = useState<Filter>("all");
  const nextId = useRef(4);

  const addTask = () => {
    const title = draft.trim();
    if (!title) return;
    const id = nextId.current++;
    setTasks(prev => [...prev, { id, title, done: false }]);
    setDraft("");
  };

  const toggleTask = (id: number) =>
    setTasks(prev => prev.map(t => (t.id === id ? { ...t, done: !t.done } : t)));

  const removeTask = (id: number) =>
    setTasks(prev => prev.filter(t => t.id !== id));

  const clearDone = () =>
    setTasks(prev => prev.filter(t => !t.done));

  const remaining = tasks.filter(t => !t.done).length;
  const visible = tasks.filter(t =>
    filter === "active" ? !t.done : filter === "done" ? t.done : true
  );

  return (
    <Col cls="w-full h-full bg-canvas p-8 items-start">
      <Col width={560} cls="h-full gap-4">
        <Row cls="w-full items-center justify-between">
          <Col cls="gap-1">
            <Text cls="text-2xl font-semibold text-fg">Tasks</Text>
            <Text id="summary" cls="text-xs text-muted">{`${remaining} remaining · ${tasks.length} total`}</Text>
          </Col>
          <Button id="clear-done" variant="ghost" disabled={remaining === tasks.length} onClick={clearDone}>
            Clear completed
          </Button>
        </Row>

        <Row cls="w-full gap-2 items-center">
          <Input
            id="new-task"
            ariaLabel="New task"
            placeholder="Add a task and press Enter..."
            cls="flex-1"
            value={draft}
            submitOnEnter
            onChange={setDraft}
            onSubmit={addTask}
          />
          <Button id="add-task" variant="primary" disabled={!draft.trim()} onClick={addTask}>
            Add
          </Button>
        </Row>

        <Row cls="gap-2 items-center">
          <Button id="filter-all" variant={filter === "all" ? "primary" : "ghost"} onClick={() => setFilter("all")}>
            All
          </Button>
          <Button id="filter-active" variant={filter === "active" ? "primary" : "ghost"} onClick={() => setFilter("active")}>
            Active
          </Button>
          <Button id="filter-done" variant={filter === "done" ? "primary" : "ghost"} onClick={() => setFilter("done")}>
            Done
          </Button>
        </Row>

        <Scroll cls="w-full flex-1">
          <Col cls="w-full gap-2">
            {visible.length === 0 ? (
              <Box cls="w-full p-6 rounded-lg bg-surface border border-subtle items-center">
                <Text cls="text-sm text-muted">No tasks in this view.</Text>
              </Box>
            ) : (
              visible.map(task => (
                <Row
                  key={task.id}
                  cls="w-full p-3 rounded-lg bg-surface border border-subtle items-center justify-between gap-3"
                >
                  <Checkbox
                    id={`task-${task.id}`}
                    checked={task.done}
                    onChange={() => toggleTask(task.id)}
                  >
                    {task.title}
                  </Checkbox>
                  <Button
                    id={`del-${task.id}`}
                    variant="ghost"
                    onClick={() => removeTask(task.id)}
                  >
                    Remove
                  </Button>
                </Row>
              ))
            )}
          </Col>
        </Scroll>
      </Col>
    </Col>
  );
}
