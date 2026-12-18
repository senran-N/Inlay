import {test} from 'inlay:test';
export function render(){
 return <Table columns={['Only']} rows={[[1],[2]]} cellRanges={[{top:1,bottom:0,left:0,right:0}]}/>;
}
test('inverted rectangle cannot render',async t=>{await t.settle();});
