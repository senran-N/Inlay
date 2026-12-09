const probes = Array.from({length: 10000}, (_, i) => "Probe " + String(i + 1).padStart(5, "0"));

export function render() {
  const [samples, setSamples] = useState(0);
  const [search, setSearch] = useState("");
  const query = search.trim().toLowerCase();
  const visible = useMemo(() => query ? probes.filter(name => name.toLowerCase().includes(query)) : probes, [query]);

  return <Col width={680} height={700} padding={28} gap={14}>
    <Text fontSize={28}>Sensor monitor</Text>
    <Row gap={12} height={40}>
      <Button id="receive" width={150} onClick={() => setSamples(samples + 1)}>Receive sample</Button>
      <Badge id="counter" variant="accent">{"Samples received: " + samples}</Badge>
    </Row>
    <Text id="latest">{samples ? "Latest sequence: " + samples : "Waiting for first sample"}</Text>
    <Input id="filter" ariaLabel="Filter probes" placeholder="Filter probes by name or ID" width={350}
      value={search} onChange={setSearch} />
    <Text>{visible.length + " matching probes"}</Text>
    <VirtualList id="probes" count={visible.length} width={550} height={390} itemHeight={30}
      renderItem={i => <Text height={30}>{visible[i]}</Text>} />
  </Col>;
}
