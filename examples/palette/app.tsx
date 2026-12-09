import { ResultList } from "./ResultList";

export function render() {
  const [query, setQuery] = useState("");
  return (
    <Col cls="w-full h-full bg-canvas p-6 gap-4">
      <Text cls="text-xl font-semibold">Color notebook</Text>
      <Row cls="gap-2 items-center">
        <Input id="filter" ariaLabel="Filter colors" placeholder="Find a name or hex code"
          width={250} value={query} onChange={setQuery} />
        <Button id="clear" variant="ghost" disabled={!query} onClick={() => setQuery("")}>Clear</Button>
      </Row>
      <ResultList query={query} />
    </Col>
  );
}
