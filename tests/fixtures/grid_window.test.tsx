import {createWindowedGrid, DataGrid} from 'inlay:grid';
import {expect, test} from 'inlay:test';

const names=new Map<number,string>();
const calls:number[]=[];
let failNext=false;
const model=createWindowedGrid([{key:'name',title:'Name',width:220,required:true},{key:'id',readOnly:true,width:140}],{
    rowCount:1_000_000,pageSize:3,
    load({start,count}){
        calls.push(start);
        if(failNext){failNext=false;throw Error('offline');}
        return Array.from({length:count},(_,i)=>[names.get(start+i)??'Item '+(start+i),start+i]);
    },
    commit(changes){
        for(const c of changes)names.set(c.row,String(c.value));
        return true;
    }
});
export function render(){
    const [log,setLog]=useState('');
    return <Col cls="w-full h-full bg-surface p-4 gap-3">
        <DataGrid id="orders" model={model} height={210} onChange={changes=>setLog(changes[0].row+' '+changes[0].value)}/>
        <Text id="log">{'Edit '+log}</Text>
    </Col>;
}
test('navigate, edit and reload the last row of a million',async t=>{
    await t.settle();
    expect((await t.get({id:'orders-status'})).label).toBe('Rows 1-3 of 1000000');
    expect((await t.get({id:'orders-previous'})).disabled).toBeTruthy();
    await t.click({id:'orders-next'});await t.settle();
    expect((await t.get({id:'orders-address'})).label).toBe('4 / Name');
    await t.click({id:'orders-last'});await t.settle();
    expect((await t.get({id:'orders-next'})).disabled).toBeTruthy();
    expect((await t.get({id:'orders-status'})).label).toBe('Rows 1000000-1000000 of 1000000');
    await t.click({role:'StaticText',text:'Item 999999'},{double:true});await t.settle();
    expect((await t.get({id:'orders-first'})).disabled).toBeTruthy();
    await t.key('a',{ctrl:true});await t.type(null,'Revised');await t.key('Enter');await t.settle();
    expect((await t.get({id:'log'})).label).toBe('Edit 999999 Revised');
    expect((await t.get({id:'orders-updated'})).label).toBe('Updated 1 cell');
    await t.click({id:'orders-previous'});await t.settle();
    expect((await t.find({id:'orders-updated'})).found).toBeFalsy();
    failNext=true;
    await t.click({id:'orders-next'});await t.settle();
    expect((await t.get({id:'orders-status'})).label).toContain('offline');
    await t.click({id:'orders-reload'});await t.settle();
    expect((await t.find({role:'StaticText',text:'Revised'})).found).toBeTruthy();
    await t.click({id:'orders-first'});await t.settle();
    expect(calls).toEqual([0,3,999999,999996,999999,999999,0]);
});
