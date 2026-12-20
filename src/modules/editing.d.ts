declare module "inlay:grid" {
  export type Cell=string|number;
  export interface Column { key:string;title?:string;width?:number;fixed?:boolean|'left'|'right';type?:'text'|'number'|'select'|'date';options?:string[];readOnly?:boolean;min?:number;max?:number;required?:boolean;validate?:(v:Cell,row:number)=>string|void }
  export interface Point {row:number;column:number}
  export interface Range {top:number;bottom:number;left:number;right:number}
  export type Edit=Point & {value:Cell};export type Change=Edit & {previous:Cell;key:string};
  export interface Grid {
    readonly active:Point;readonly ranges:Range[];readonly values:Cell[][];readonly display:Cell[][];readonly columns:Column[];readonly value:Cell;readonly canUndo:boolean;readonly canRedo:boolean;
    move(key:string,shift?:boolean,ctrl?:boolean,page?:number):boolean;select(row:number,column:number,extend?:boolean,add?:boolean):void;
    transact(changes:Edit[]):Change[];sort(column:number,descending?:boolean):void;reorder(from:number,to:number):void;pin(column:number,side:false|'left'|'right'):void;
    edit(value:Cell):Change[];copy():string;paste(text:string):Change[];undo():Change[];redo():Change[];
  }
  export function readTSV(text:string):string[][];
  export function createGrid(columns:Column[],rows:Cell[][]):Grid;
  export interface PageRequest {readonly start:number;readonly count:number;readonly requestId:number}
  export interface GridProvider {
    rowCount:number;pageSize:number;
    load(request:PageRequest):Cell[][]|Promise<Cell[][]>;
    commit?:(changes:Change[])=>boolean;
  }
  export type GridWindow=PageRequest & (
    {readonly status:'empty'|'loading'} |
    {readonly status:'error';readonly error:string} |
    {readonly status:'ready';readonly grid:Omit<Grid,'sort'>;readonly updated:number});
  export interface WindowedGrid {
    readonly rowCount:number;readonly pageSize:number;readonly state:GridWindow;
    request(row:number):void;subscribe(listener:()=>void):()=>void;
  }
  export function createWindowedGrid(columns:Column[],provider:GridProvider):WindowedGrid;
  export function DataGrid(p:{id:string;model:Grid|WindowedGrid;width?:number;height?:number;reorderable?:boolean;onSelectionChange?:(cell:Point,ranges:Range[])=>void;onChange?:(changes:Change[])=>void;onColumnOrder?:(keys:string[])=>void}):JSX.Element;
}
declare module 'inlay:rich' {
 export type BuiltinBlock='paragraph'|'title'|'heading'|'quote'|'bullet'|'ordered'|'code'|'task'|'done';
 export type Block=BuiltinBlock|(string&{});
 export interface RichSchema {readonly blocks:readonly string[];readonly custom:readonly string[];readonly tree?:Readonly<Record<string,readonly string[]>>;}
export interface RichTreeNode {type:Block;indent?:number;runs:{text:string;marks:Marks}[];children:RichTreeNode[];}
 export interface RichCommandContext {
   readonly doc:Document;readonly from:number;readonly to:number;
   replace(from:number,to:number,text:string,marks?:Marks):Operation|undefined;
   format(from:number,to:number,attrs:Marks):Operation|undefined;
   block(from:number,to:number,type:Block):Operation|undefined;
   select(from:number,to?:number):void;notice(message:string):void;
   native(name:string,permission:'read'|'write'|'execute'|'admin',command:string,input?:string):string;
 }
 export interface RichPlugin {key:string;label:string;ariaLabel?:string;title?:string;shortcut?:{key:string;mod?:boolean;shift?:boolean;alt?:boolean};run(context:RichCommandContext):void;}
 export interface RichBlockTool {type:Block;label?:string;}
 export interface BlockViewProps {type:Block;index:number;indent:number;runs:{text:string;marks:Marks}[];text:string;document:Document;editable?:boolean;update?:(text:string)=>void;}
 export interface RichBlocksProps {id:string;document:Document;nodeViews?:Record<string,(props:BlockViewProps)=>JSX.Element>;readOnly?:boolean;height?:number;minBlockHeight?:number;maxBlockHeight?:number;labels?:{block?:string};onChange?:(op:Operation)=>void;}
 export interface Marks {bold?:boolean;italic?:boolean;underline?:boolean;strikethrough?:boolean;code?:boolean;link?:string|null;color?:string|null;highlight?:string|null;image?:string;embed?:string;table?:string[][];block?:Block;indent?:number}
 export type CharacterRange=[firstId:string,count:number];
 export interface CellChange<T=number|string> {row:T;column:T;value:string}
 export type Operation={actor:string;clock:number}&(
   {kind:'replace';ranges:CharacterRange[];after:string;runs:Run[];paragraph?:{id:string;type:Block}}|
   {kind:'format';ranges:CharacterRange[];format:Marks}|
   {kind:'cells';table:string;changes:CellChange[]}|
   {kind:'insertAxis';table:string;axis:'row'|'column';after:number|string}|
   {kind:'deleteAxis';table:string;axis:'row'|'column';id:number|string}|
   {kind:'insert';id:string;type:Block;text:string;runs?:Run[];parent:string;index:number}|
   {kind:'remove';id:string}|
   {kind:'move';id:string;parent:string;index:number}|
   {kind:'paste';tree:TreeClipboard;parent:string;index:number}|
   {kind:'toggle';target:number;enabled:boolean});
 export interface Run {text:string;marks:Marks}
 export interface Cursor {actor:string;anchor:string;head:string}
 export type ClockInterval=[actor:string,first:number,last:number];
 export type Packet={schema:6}&({kind:'sync';seen:ClockInterval[];reply?:boolean}|{kind:'ops';ops:Operation[]}|{kind:'cursor';cursor:Cursor}|{kind:'leave';actor:string});
 export interface Document {
   readonly actor:string;readonly length:number;readonly schema:()=>{blocks:string[]};readonly text:string;readonly version:number;readonly revision:number;readonly canUndo:boolean;readonly canRedo:boolean;
   byteAt(index:number):number;indexAt(utf8Byte:number):number;unitAt(index:number):number;indexFromUnit(utf16Offset:number):number;
   paragraph(index:number):{start:number;end:number;index:number;type:Block;indent?:number};selectionMarks(from:number,to:number):Marks;
   clear(from:number,to:number):Operation;search(text:string,caseSensitive?:boolean):{from:number;to:number}[];
   replaceMarkdown(from:number,to:number,md:string):Operation;
   replaceRuns(from:number,to:number,runs:Run[],firstBlock?:Block):Operation;pasteHTML(from:number,to:number,html:string):Operation;
   copy(from:number,to:number):{text:string;html:string;runs:Run[]};resolve(c:Cursor):{actor:string;anchor?:number;head?:number};
   subscribe(fn:(content:boolean)=>void):()=>void;marksAt(index:number):Marks;replace(from:number,to:number,text:string,marks?:Marks):Operation;
   format(from:number,to:number,marks:Marks):Operation;block(from:number,to:number,block:Block):Operation;setIndent(from:number,to:number,indent:number):Operation;
   editCells(at:number,changes:CellChange<number>[]):Operation;
   mergeCells(at:number,top:number,left:number,bottom:number,right:number):Operation;
   splitCell(at:number,row:number,column:number):Operation;
   /** Insert before index, or append at length. Axis zero is permanent. */
   insertAxis(at:number,axis:'row'|'column',index:number):Operation;
   deleteAxis(at:number,axis:'row'|'column',index:number):Operation;
   insertObject(at:number,kind:'table',value:string[][]):Operation;insertObject(at:number,kind:'image'|'embed',value:string):Operation;
   insertNode(parent:string,index:number,type:Block,text?:string,runs?:Run[]):Operation;
   moveNode(id:string,parent:string,index:number):Operation;removeNode(id:string):Operation;
   cutNode(id:string):TreeClipboard;pasteNode(clipboard:TreeClipboard,parent:string,index:number):Operation;
   nodeTree():TreeNode[];treeDocument():TreeDocument;
   undo():Operation|undefined;redo():Operation|undefined;receive(batch:Operation[]):number;operations():Operation[];serialize():string;
   cursor(anchor:number,head?:number):Cursor;presence(c:Cursor):void;leave(actor:string):void;cursors():{actor:string;anchor?:number;head?:number}[];
   blocks():{type:Block;indent?:number;runs:{text:string;marks:Marks}[]}[];tree():RichTreeNode[];html():string;markdown():string;
 }
 export function createSchema(definition?:{blocks?:readonly string[];tree?:Readonly<Record<string,readonly string[]>>}):RichSchema;

 export interface TreeNode {id:string;type:Block;text:string;runs?:{text:string;marks:Marks}[];children:TreeNode[];}
 export interface TreeNodeInput {type:Block;text?:string;runs?:{text:string;marks:Marks}[];children?:TreeNodeInput[];}
 export interface TreeClipboard {type:Block;text:string;runs?:{text:string;marks:Marks}[];children:TreeClipboard[];}
 export interface TreeDocument {
   readonly actor:string;readonly version:number;
   subscribe(fn:()=>void):()=>void;
   tree():TreeNode[];schema():RichSchema;
   insert(parent:string,index:number,type:Block,text?:string):Operation;
   move(id:string,parent:string,index:number):Operation;
   cut(id:string):TreeClipboard;
   paste(clipboard:TreeClipboard,parent:string,index:number):Operation;
   remove(id:string):Operation;undo():Operation|undefined;redo():Operation|undefined;
   receive(batch:Operation[]):number;operations():Operation[];serialize():string;
 }
 export function createTreeDocument(actor:string,schema:RichSchema,initial?:TreeNodeInput[]):TreeDocument;
 export function treeFromRich(doc:Document,actor:string):TreeDocument;
 export function richFromTree(tree:TreeDocument,actor:string):Document;
 export function createDocument(actor:string,initial?:string,schema?:RichSchema):Document;
 export function openDocument(actor:string,json:string):Document;
 export function compactDocument(doc:Document):string;
 export function fromHTML(actor:string,html:string,schema?:RichSchema):Document;
 export function fromMarkdown(actor:string,markdown:string,schema?:RichSchema):Document;
 export function attachSocket(doc:Document,socket:WebSocket,onError?:(e:unknown)=>void):{cursor(anchor:number,head?:number):void;sync():void;close():void};
 export function connectDocument(doc:Document,send:(packet:Packet)=>void):{receive(packet:Packet):void;cursor(anchor:number,head?:number):void;sync():void;close():void};
 export interface EditorProps {id:string;label?:string;document:Document;embed?:(key:string)=>JSX.Element;nodeViews?:Record<string,(props:BlockViewProps)=>JSX.Element>;plugins?:RichPlugin[];blockTools?:RichBlockTool[];height?:number;fontSize?:number;placeholder?:string;readOnly?:boolean;labels?:Record<string,string>;onChange?:(op:Operation)=>void;onCursor?:(c:Cursor)=>void}
 export function RichEditor(props:EditorProps):JSX.Element;
 export function RichBlocks(props:RichBlocksProps):JSX.Element;
 export function RichView(props:Pick<EditorProps,'document'|'embed'|'nodeViews'> & {id?:string;height?:number;onActivate?:()=>void;onEditCell?:(at:number,row:number,column:number)=>void}):JSX.Element;
}
