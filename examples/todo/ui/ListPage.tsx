// Page owns the width contract all the way to the scrolling content. Header,
// composer and filters stay reachable when only the collection overflows.
interface ListPageProps {
  title: string;
  detail: string;
  action?: JSX.Element;
  tools?: JSX.Element;
  filters?: JSX.Element;
  children?: JSX.Element;
}

export function ListPage(props: ListPageProps) {
  return (
    <Col cls="w-full h-full bg-surface items-center px-5 pt-6 md:px-10 md:pt-14">
      <Col cls="w-full max-w-[608px] h-full gap-6">
        <Col cls="w-full gap-2">
          <Row cls="w-full items-center gap-3">
            <Box cls="flex-1 min-w-0"><Text cls="type-title md:text-3xl text-fg">{props.title}</Text></Box>
            {props.action}
          </Row>
          <Text id="summary" cls="text-sm text-muted">{props.detail}</Text>
        </Col>
        {props.tools}
        <Col cls="w-full flex-1 min-h-0 gap-2">
          {props.filters}
          <Scroll cls="w-full flex-1">
            <Col cls="w-full">{props.children}</Col>
          </Scroll>
        </Col>
      </Col>
    </Col>
  );
}

// Only the middle column wraps. The secondary action never competes with
// the label for intrinsic width, even for long translated names.
export function ListRow(props: {
  key?: number | string;
  leading?: JSX.Element;
  trailing?: JSX.Element;
  children?: JSX.Element;
}) {
  return (
    <Row cls="w-full items-center gap-3 py-2 border-b border-line">
      {props.leading}
      <Col cls="flex-1 min-w-0 gap-1">{props.children}</Col>
      {props.trailing}
    </Row>
  );
}

export function FilterButton(props: { id: string; label: string; selected: boolean; onClick: () => void }) {
  return (
    <Box cls={props.selected ? "border-b-2 border-accent pb-2" : "pb-2"}>
      <Button id={props.id} variant="ghost" onClick={props.onClick}
        cls={props.selected ? "px-0 font-semibold text-fg" : "px-0 text-muted hover:text-fg"}>
        {props.label}
      </Button>
    </Box>
  );
}
