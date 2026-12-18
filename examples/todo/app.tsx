import { ListPage, ListRow, FilterButton } from "./ui/ListPage";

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

  const action = (
    <Button id="clear-done" variant="ghost" cls="px-0 text-muted hover:text-fg"
      disabled={remaining === tasks.length} onClick={clearDone}>Clear completed</Button>
  );
  const tools = (
    <Row cls="w-full gap-2 items-center">
      <Input id="new-task" ariaLabel="New task" placeholder="Add a task" ariaDescription="Press Enter to add"
        size="lg" cls="flex-1 min-w-0 rounded-lg bg-canvas" value={draft}
        submitOnEnter onChange={setDraft} onSubmit={addTask} />
      <Button id="add-task" variant="primary" icon="plus" size="lg" cls="rounded-lg"
        disabled={!draft.trim()} onClick={addTask}>Add</Button>
    </Row>
  );
  const filters = (
    <Row cls="w-full items-center gap-6 border-b border-line">
      <FilterButton id="filter-all" label="All" selected={filter === "all"} onClick={() => setFilter("all")} />
      <FilterButton id="filter-active" label="Active" selected={filter === "active"} onClick={() => setFilter("active")} />
      <FilterButton id="filter-done" label="Done" selected={filter === "done"} onClick={() => setFilter("done")} />
    </Row>
  );

  return (
    <ListPage title="Tasks" detail={`${remaining} remaining · ${tasks.length} total`}
      action={action} tools={tools} filters={filters}>
      {visible.length === 0 && (
        <Box cls="w-full py-8 items-center"><Text cls="text-muted">No tasks in this view.</Text></Box>
      )}
      {visible.map(task => (
        <ListRow key={task.id}
          leading={<Checkbox id={`task-${task.id}`} ariaLabel={task.title} checked={task.done}
            onChange={() => toggleTask(task.id)} />}
          trailing={<Button id={`del-${task.id}`} ariaLabel={`Remove ${task.title}`}
            variant="ghost" icon="trash" tooltip="Remove task" cls="w-8 p-0 text-muted hover:text-danger transition-colors"
            onClick={() => removeTask(task.id)} />}>
          <Text cls={task.done ? "type-body text-muted" : "type-body text-fg"} onClick={() => toggleTask(task.id)}>{task.title}</Text>
        </ListRow>
      ))}
    </ListPage>
  );
}
