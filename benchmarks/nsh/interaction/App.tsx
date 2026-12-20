import { mount, signal, Text, View } from "nsh";
import { Window } from "nsh/desktop";
import { Button, chain, createRichEditor, insertText, RichEditor, setTextSelection, StarterKit } from "nsh/base";
const content = "Hello world";
function App() {
  const editor = createRichEditor({ extensions: [StarterKit], content, format: "markdown" });
  const current = signal(content);
  let inserted = false;
  return <View style={{ flex: 1 }}>
    <Button testID="edit" onPress={() => {
      editor.run(chain([setTextSelection(1, inserted ? 2 : 1), insertText(inserted ? "" : "x")]));
      inserted = !inserted;
      const text = (node: any): string => node.text ?? (node.content ?? []).map(text).join("");
      current.set(text(editor.getJSON()));
    }}>Edit</Button>
    <Text testID="value">{"value:" + current()}</Text>
    <RichEditor editor={editor} testID="perf-editor" style={{ flex: 1 }} />
  </View>;
}
mount(() => <Window id="main">{App}</Window>);
