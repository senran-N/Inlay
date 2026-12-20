import { mount, signal, Text, View } from "nsh";
import { Window } from "nsh/desktop";
import { Button, createRichEditor, RichEditor, StarterKit, TableKit, addRowAfter } from "nsh/base";
const rows = Array.from({ length: 40 }, (_, i) => `| R${i} | ${i} | alpha | beta |`).join("\n");
const content = "| Key | Value | Left | Right |\n| --- | --- | --- | --- |\n" + rows + "\n";
function App() {
  const editor = createRichEditor({ extensions: [StarterKit, TableKit], content, format: "markdown" });
  const count = signal(41);
  function recount() {
    let n = 0;
    const walk = (node: any) => { if (node.type === "tableRow") n++; for (const child of node.content || []) walk(child); };
    walk(editor.getJSON());
    count.set(n);
  }
  return <View style={{ flex: 1 }}>
    <Button testID="edit" onPress={() => { editor.run(addRowAfter()); recount(); }}>Insert row</Button>
    <Text testID="rows">{`rows:${count()}`}</Text>
    <RichEditor editor={editor} testID="perf-editor" style={{ flex: 1 }} />
  </View>;
}
mount(() => <Window id="main">{App}</Window>);