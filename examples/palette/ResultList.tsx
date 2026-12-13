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
    <Box cls="w-full max-w-[1080px] grid-cols-2 md:grid-cols-4 gap-4 pt-2">
      {matches.length === 0 && <Text cls="text-muted">No matching colors</Text>}
      {matches.map(c => (
        <Col key={c.hex} cls="w-full min-w-0 gap-2">
          <Box cls="w-full h-24 md:h-36 rounded-xl" bg={c.hex} />
          <Col cls="gap-1">
            <Text cls="font-semibold text-fg">{c.name}</Text>
            <Text cls="text-sm text-muted font-mono" selectable>{c.hex}</Text>
          </Col>
        </Col>
      ))}
    </Box>
  );
}
