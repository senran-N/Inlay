# Windowed DataGrid

`createWindowedGrid` lets the host serve one rectangular page at a time. The native Table scrolls within that page. **First**, **Previous**, **Next**, and **Last** request another page. **Reload** reads the current page again. For a complete in-memory table with local sorting, see [createGrid](EDITING.md#datagrid).

```tsx
import {createWindowedGrid, DataGrid} from 'inlay:grid';

const names = new Map<number, string>();
const orders = createWindowedGrid([
	{key: 'name', title: 'Name', required: true},
	{key: 'id', readOnly: true, fixed: 'left'}
], {
	rowCount: 1_000_000,
	pageSize: 50,
	load({start, count}) {
		return Array.from({length: count}, (_, i) => {
			const row = start + i;
			return [names.get(row) ?? 'Item ' + row, row];
		});
	},
	commit(changes) {
		for (const change of changes) names.set(change.row, String(change.value));
		return true;
	}
});

export function render() {
	return <DataGrid model={orders} id="orders" height={320} reorderable/>;
}
```

The example generates names on demand. Its map stores only edited names and lasts for the life of the script. Keep the model stable across renders.

## Requests and results

`rowCount` is a nonnegative safe integer. `pageSize` is a positive safe integer. Choose a size that fits the host's memory and script budget. The grid copies and projects up to `pageSize` rows across all columns. It holds no cache of earlier pages.

The first request starts at zero. With zero rows the grid shows **No rows** and skips `load`. Call `orders.request(729)` to load the page containing zero-based row 729. For the example, `start` is 700 and `count` is 50. An out-of-range request throws `RangeError`. Requesting the same page again reloads it.

`load({start, count, requestId})` returns `Cell[][]` or a promise for it. Return exactly `count` rows in global order. The last request can be shorter than `pageSize`. Each row contains one string or finite number per original column. The grid rejects missing cells, extra rows, and malformed pages. Column edit rules apply when writing cells.

Each request increments `requestId`. A new request immediately removes the previous page. The host owns cancellation of outstanding work. The grid ignores late results and failures, including those for a previous request at the same offset. A load failure shows the error and **Retry**.

`orders.state` exposes the request fields and `status`. The possible states are `empty`, `loading`, `error` with `error`, and `ready` with `grid` and `updated`. `orders.subscribe(listener)` returns an unsubscribe function. DataGrid subscribes automatically. The grid does no polling.

## Edits and coordinates

- Without `commit`, the page is read-only. With `commit`, column validation runs before the host receives a batch. The host must accept the entire batch synchronously and return `true`, or reject it without applying any changes. Return `false` or throw to reject. Rejection leaves cells and history unchanged. For remote storage, commit to an authoritative local store first and handle network synchronization in the host.
- `commit`, `onChange`, and returned changes use zero-based global row indices and original column indices and keys. Custom validators receive the global row. `onSelectionChange` reports global rows and display columns. The address and page labels count from one.
- `state.grid` takes page-local display coordinates for selection and transactions. `values` and `display` contain only the loaded page. `Ctrl+A`, range selection, and clipboard operations stay within the page. Pasting across its edge rejects the whole batch.
- Successful edits, undo, and redo update `state.updated` with the number of changed cells in the last batch. DataGrid displays that count. `onChange` observes successful UI edits. Saving belongs in `commit` so programmatic edits follow the same path.
- Paging controls are disabled while editing. Finish or cancel a draft before calling `request` from host code. A new request replaces the editor, selection, and undo history. Old page handles cannot write. Column order and pinning persist.
- The provider owns global ordering. Keep row positions stable across reads and writes, or map them to record IDs in the host. Create a new model when the total or dataset changes. There is no global scrollbar or cross-page sort in this mode.
