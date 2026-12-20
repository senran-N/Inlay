import { mount, View } from "nsh";
import { Window } from "nsh/desktop";
import { Button, chain, createRichEditor, insertText, RichEditor, setMeta, setTextSelection, StarterKit, undo } from "nsh/base";
const content = Array.from({ length: 200 }, (_, i) =>
  (`Paragraph ${String(i).padStart(6, "0")}: ` + "ordinary text ".repeat(6)).slice(0, 80)
).join("\n\n");
function App() {
  const editor = createRichEditor({ extensions: [StarterKit], content, format: "markdown" });
  let inserted = false;
  return <View style={{ flex: 1 }}>
    <Button testID="edit" onPress={() => {
      // Start an undo group for every change, even within NSH's 500 ms window.
      editor.run(chain([
        setMeta("closeHistory$", true),
        setTextSelection(21, inserted ? 22 : 21), insertText(inserted ? "" : "x"),
      ]));
      inserted = !inserted;
    }}>Edit</Button>
    <Button testID="undo" onPress={() => { editor.run(undo()); }}>Undo</Button>
    <RichEditor editor={editor} testID="perf-editor" style={{ flex: 1 }} />
  </View>;
}
mount(() => <Window id="main">{App}</Window>);