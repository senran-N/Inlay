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
  export function DataGrid(p:{id:string;model:Grid;width?:number;height?:number;reorderable?:boolean;onSelectionChange?:(cell:Point,ranges:Range[])=>void;onChange?:(changes:Change[])=>void;onColumnOrder?:(keys:string[])=>void}):JSX.Element;
}
declare module 'inlay:rich' {
 export type Block='paragraph'|'title'|'heading'|'quote'|'bullet'|'ordered'|'code'|'task'|'done';
 export interface Marks {bold?:boolean;italic?:boolean;underline?:boolean;strikethrough?:boolean;code?:boolean;link?:string|null;color?:string|null;highlight?:string|null;image?:string;embed?:string;table?:string[][];block?:Block}
 export type CharacterRange=[firstId:string,count:number];
 export type Operation={actor:string;clock:number}&(
   {kind:'replace';ranges:CharacterRange[];after:string;runs:Run[];paragraph?:{id:string;type:Block}}|
   {kind:'format';ranges:CharacterRange[];format:Marks}|
   {kind:'toggle';target:number;enabled:boolean});
 export interface Run {text:string;marks:Marks}
 export interface Cursor {actor:string;anchor:string;head:string}
 export type ClockInterval=[actor:string,first:number,last:number];
 export type Packet={schema:3}&({kind:'sync';seen:ClockInterval[];reply?:boolean}|{kind:'ops';ops:Operation[]}|{kind:'cursor';cursor:Cursor}|{kind:'leave';actor:string});
 export interface Document {
   readonly actor:string;readonly length:number;readonly text:string;readonly version:number;readonly revision:number;readonly canUndo:boolean;readonly canRedo:boolean;
   byteAt(index:number):number;indexAt(utf8Byte:number):number;unitAt(index:number):number;indexFromUnit(utf16Offset:number):number;
   paragraph(index:number):{start:number;end:number;index:number;type:Block};selectionMarks(from:number,to:number):Marks;
   clear(from:number,to:number):Operation;search(text:string,caseSensitive?:boolean):{from:number;to:number}[];
   replaceMarkdown(from:number,to:number,md:string):Operation;
   replaceRuns(from:number,to:number,runs:Run[],firstBlock?:Block):Operation;pasteHTML(from:number,to:number,html:string):Operation;
   copy(from:number,to:number):{text:string;html:string;runs:Run[]};resolve(c:Cursor):{actor:string;anchor?:number;head?:number};
   subscribe(fn:(content:boolean)=>void):()=>void;marksAt(index:number):Marks;replace(from:number,to:number,text:string,marks?:Marks):Operation;
   format(from:number,to:number,marks:Marks):Operation;block(from:number,to:number,block:Block):Operation;
   insertObject(at:number,kind:'table',value:string[][]):Operation;insertObject(at:number,kind:'image'|'embed',value:string):Operation;
   undo():Operation|undefined;redo():Operation|undefined;receive(batch:Operation[]):number;operations():Operation[];serialize():string;
   cursor(anchor:number,head?:number):Cursor;presence(c:Cursor):void;leave(actor:string):void;cursors():{actor:string;anchor?:number;head?:number}[];
   blocks():{type:Block;runs:{text:string;marks:Marks}[]}[];html():string;markdown():string;
 }
 export function createDocument(actor:string,initial?:string):Document;
 export function openDocument(actor:string,json:string):Document;
 export function fromHTML(actor:string,html:string):Document;
 export function fromMarkdown(actor:string,markdown:string):Document;
 export function attachSocket(doc:Document,socket:WebSocket,onError?:(e:unknown)=>void):{cursor(anchor:number,head?:number):void;sync():void;close():void};
 export function connectDocument(doc:Document,send:(packet:Packet)=>void):{receive(packet:Packet):void;cursor(anchor:number,head?:number):void;sync():void;close():void};
 export interface EditorProps {id:string;label?:string;document:Document;embed?:(key:string)=>JSX.Element;height?:number;fontSize?:number;placeholder?:string;readOnly?:boolean;labels?:Record<string,string>;onChange?:(op:Operation)=>void;onCursor?:(c:Cursor)=>void}
 export function RichEditor(props:EditorProps):JSX.Element;
 export function RichView(props:Pick<EditorProps,'document'|'embed'>):JSX.Element;
}
