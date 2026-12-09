const colors = [
  { name: "Apricot", hex: "#E7A477" },
  { name: "Moss", hex: "#779477" },
  { name: "Lake", hex: "#628CAA" },
  { name: "Plum", hex: "#A27990" },
];

export function ResultList(props: { query: string }) {
  const term = props.query.trim().toLowerCase();
  const matches = colors.filter(c => c.name.toLowerCase().includes(term) || c.hex.toLowerCase().includes(term));
  return (
    <Col cls="gap-2">
      {matches.length === 0 && <Text>No matching colors</Text>}
      {matches.map(c => (
        <Row key={c.hex} cls="gap-3 items-center">
          <Box width={18} height={18} radius={4} bg={c.hex} />
          <Text>{c.name}</Text>
          <Text cls="text-muted font-mono">{c.hex}</Text>
        </Row>
      ))}
    </Col>
  );
}
