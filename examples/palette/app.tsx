import { ResultList } from "./ResultList";

export function render() {
  const [query, setQuery] = useState("");
  return (
    <Col cls="w-full h-full bg-surface p-5 md:px-8 gap-4">
      <Row cls="w-full items-center gap-3">
        <Text cls="type-title text-fg">Color notebook</Text>
      </Row>
      <Row cls="w-full max-w-[320px] gap-2 items-center">
        <Input id="filter" ariaLabel="Filter colors" leadingIcon="search" placeholder="Find a name or hex code"
          cls="flex-1 min-w-0 bg-canvas" value={query} onChange={setQuery} />
        <Button id="clear" variant="ghost" tooltip="Show all colors" disabled={!query} onClick={() => setQuery("")}>Clear</Button>
      </Row>
      <Scroll cls="w-full flex-1 min-h-0">
        <ResultList query={query} />
      </Scroll>
    </Col>
  );
}
