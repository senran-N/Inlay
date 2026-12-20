import { mount, signal, Text, View } from "nsh";
import { Window } from "nsh/desktop";
import {
  Button, chain, createRichEditor, mergeCells, RichEditor, setCellSelection, splitCell, StarterKit, TableKit,
} from "nsh/base";
// Same 2x2 table as the Inlay merge/split UI fixture.
const content = "| A | B |\n| --- | --- |\n| C | D |\n";
function App() {
  const editor = createRichEditor({ extensions: [StarterKit, TableKit], content, format: "markdown" });
  const info = signal("init");
  // Header cells are not counted separately from body cells here.
  const count = () => {
    let n = 0;
    const walk = (x: any) => {
      if (!x || typeof x !== "object") return;
      if (x.type === "tableCell" || x.type === "tableHeader") n++;
      for (const k of Object.keys(x)) {
        const v = x[k];
        if (Array.isArray(v)) v.forEach(walk);
        else if (v && typeof v === "object") walk(v);
      }
    };
    walk(editor.getJSON());
    return n;
  };
  const initial = count();
  function merge() {
    // Cell positions before C and D in the 2x2 table at document start.
    editor.run(chain([setCellSelection({ anchorCell: 14, headCell: 19 }), mergeCells()]));
    const n = count();
    const json = JSON.stringify(editor.getJSON());
    info.set(n < initial && json.includes('"colspan":2') ? "merged" : "merge-failed-" + initial + "-" + n);
  }
  function split() {
    editor.run(chain([splitCell()]));
    const n = count();
    info.set(n === initial ? "split" : "split-failed-" + initial + "-" + n);
  }
  return <View style={{ flex: 1 }}>
    <Button testID="merge" onPress={merge}>Merge cells</Button>
    <Button testID="split" onPress={split}>Split cell</Button>
    <Text testID="info">{info()}</Text>
    <RichEditor editor={editor} testID="perf-editor" style={{ flex: 1 }} />
  </View>;
}
mount(() => <Window id="main">{App}</Window>);
