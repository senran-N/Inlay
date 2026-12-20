import { mount, signal, Text, View } from "nsh";
import { Window } from "nsh/desktop";
import { Button, chain, createRichEditor, insertText, RichEditor, setTextSelection, StarterKit, TableKit } from "nsh/base";
const rows = Array.from({ length: 40 }, (_, i) => `| R${i} | ${i} | alpha | beta |`).join("\n");
const content = "| Key | Value | Left | Right |\n| --- | --- | --- | --- |\n" + rows + "\n";
function App() {
  const editor = createRichEditor({ extensions: [StarterKit, TableKit], content, format: "markdown" });
  const first = signal("Key");
  let inserted = false;
  function readFirst() {
    let text = "";
    const walk = (node: any) => { if (node.type === "text" && !text) text = node.text; for (const child of node.content || []) walk(child); };
    walk(editor.getJSON());
    first.set(text);
  }
  return <View style={{ flex: 1 }}>
    <Button testID="edit" onPress={() => { editor.run(chain([setTextSelection(4, inserted ? 5 : 4), insertText(inserted ? "" : "x")])); inserted = !inserted; readFirst(); }}>Edit cell</Button>
    <Text testID="first">{`cell:${first()}`}</Text>
    <RichEditor editor={editor} testID="perf-editor" style={{ flex: 1 }} />
  </View>;
}
mount(() => <Window id="main">{App}</Window>);