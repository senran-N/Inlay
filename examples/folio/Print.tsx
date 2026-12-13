// Original vector print. The same palette identifies a row and its reading pane.
const inks = [
  ['#F6B684', '#FFDFAC', '#DD7961', '#9B5561', '#463E5D', '#262F46'],
  ['#AECFCE', '#FFE8BD', '#7BA4A1', '#477F83', '#27505E', '#183847'],
  ['#B5B0DA', '#F8D1D1', '#9582B2', '#726494', '#514875', '#292D51'],
  ['#DDD5AA', '#FFE7BF', '#ACAD72', '#658265', '#385F56', '#223E3E']
];
export function Print(p: { index: number; small?: boolean }) {
  const [sky, haze, far, hill, near, dark] = inks[p.index % inks.length];
  const sun = p.index % 2 ? 110 : 266;
  return <Box cls={p.small ? 'w-10 h-11 shrink-0 rounded-lg overflow-hidden' : 'w-full h-[176px] rounded-xl overflow-hidden'}>
    <Canvas cls="w-full h-full" clip viewBox={[0, 0, 400, 200]}>
      <CanvasRect x={0} y={0} w={400} h={200} fill={sky} fillEnd={haze} />
      <CanvasCircle cx={sun} cy={66} r={p.small ? 49 : 31} fill="#FFF1C9" />
      <CanvasPolygon points={[0,81,66,55,102,72,134,62,198,101,263,82,294,91,332,65,400,43,400,160,0,160]} fill={far} />
      <CanvasPolygon points={[0,52,34,69,60,70,105,92,139,99,179,117,240,128,303,110,340,96,400,73,400,170,0,170]} fill={hill} />
      <CanvasRect x={0} y={124} w={400} h={76} fill={haze} fillEnd={far} />
      <CanvasPolygon points={[400,88,361,91,327,108,300,112,279,124,218,130,400,135]} fill={near} />
      <CanvasPolygon points={[0,90,45,98,81,119,153,127,109,133,177,141,0,152]} fill={near} />
      <CanvasPolygon points={[0,137,34,143,89,146,131,158,223,177,280,200,0,200]} fill={dark} />
      <CanvasPolygon points={[400,142,363,151,338,171,275,184,254,200,400,200]} fill={dark} />
      {!p.small && <CanvasPolygon points={[245,135,245,155,230,155]} fill="#FFFBDF" />}
      {!p.small && <CanvasPolygon points={[248,141,248,155,256,155]} fill={hill} />}
      {!p.small && <CanvasPolygon points={[226,157,260,157,254,161,232,161]} fill={dark} />}
      {!p.small && [0, 1, 2, 3, 4, 5, 6].map(i => <CanvasLine from={[184 + i % 3 * 19, 134 + i * 5]}
        to={[212 + i % 4 * 14, 134 + i * 5]} color="#FFF2CB" thickness={1.3} />)}
      {!p.small && [0, 1, 2].map(i => <CanvasPolyline points={[139 + i * 17, 39 - i * 5, 145 + i * 17, 42 - i * 5,
        152 + i * 17, 38 - i * 5]} color={dark} thickness={1.6} />)}
    </Canvas>
  </Box>;
}
