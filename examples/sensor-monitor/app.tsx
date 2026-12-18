const probes = Array.from({length: 10000}, (_, i) => "Probe " + String(i + 1).padStart(5, "0"));

export function render() {
  const [samples, setSamples] = useState(0);
  const [search, setSearch] = useState("");
  const query = search.trim().toLowerCase();
  const visible = useMemo(() => query ? probes.filter(name => name.toLowerCase().includes(query)) : probes, [query]);

  // All readings in this example are deterministic simulated samples.
  return <Col cls="w-full h-full bg-surface p-safe">
    <Col cls="w-full h-full max-w-[900px] px-4 md:px-8 py-4 md:py-6 gap-4">
      <Row cls="w-full items-center gap-3">
        <Box cls="w-9 h-9 rounded-xl bg-wash-accent items-center justify-center">
          <Icon name="crosshair" size={21} color="ink-accent"/>
        </Box>
        <Col cls="flex-1 min-w-0 gap-1">
          <Text cls="type-title text-fg">Sensor monitor</Text>
          <Text cls="type-detail text-muted">Simulated temperature · °C</Text>
        </Col>
      </Row>
      <Row cls="w-full items-center gap-2 pb-4 border-b border-line">
        <Col cls="flex-1 min-w-0 gap-1">
          <Text id="counter" cls="type-label text-fg">{"Samples received: " + samples}</Text>
          <Text id="latest" cls="type-detail text-muted">{samples ? "Latest sequence: " + samples : "Waiting for first sample"}</Text>
        </Col>
        <Button id="receive" variant="primary" height={42} onClick={() => setSamples(samples + 1)}>Receive sample</Button>
      </Row>
      <Row cls="w-full gap-2 items-center">
        <Input id="filter" ariaLabel="Filter probes" leadingIcon="search" placeholder="Filter by name or ID"
          cls="flex-1 min-w-0 bg-canvas" height={40} value={search} onChange={setSearch}/>
        <Button id="clear" variant="ghost" disabled={!search} onClick={() => setSearch("")}>Clear</Button>
      </Row>
      <Row cls="w-full items-center">
        <Box cls="flex-1 min-w-0"><Text cls="type-label text-secondary">{visible.length + (visible.length === 1 ? " matching probe" : " matching probes")}</Text></Box>
        <Text cls="type-detail text-muted">Latest °C</Text>
      </Row>
      {visible.length ? <VirtualList id="probes" count={visible.length} cls="w-full flex-1 min-h-0" itemHeight={40}
        renderItem={i => {
          const name = visible[i];
          const value = (187 + (Number(name.slice(6)) * 37 + samples * 7) % 98) / 10;
          return <Row cls="w-full items-center gap-3 border-b border-line pr-3" height={40}>
            <Box cls="flex-1 min-w-0"><Text cls="type-code text-fg">{name}</Text></Box>
            <Text cls="type-code text-secondary">{samples ? value.toFixed(1) : "—"}</Text>
          </Row>;
        }}/>
        : <Col cls="w-full flex-1 items-center justify-center gap-3">
          <Icon name="search" size={24} color="muted"/><Text cls="type-heading text-fg">No matching probes</Text>
          <Button id="reset" onClick={() => setSearch("")}>Show all probes</Button>
        </Col>}
    </Col>
  </Col>;
}
