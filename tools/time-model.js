"use strict";
const LightModel = (() => {
  const c = 299792458;
  const roundTrip = mm => 2e9 * mm / c;
  function parseFrame(line) {
    const [kind, seq, tick, code, count, ...fields] = line.split(",");
    if (kind !== "FRAME" || ![seq,tick,count].every(x=>/^\d+$/.test(x)) ||
        !/^-?\d+$/.test(code) || fields.length!==Number(count) || fields.length>4) return null;
    const targets=[];
    for (const field of fields) {
      const m=/^(-?\d+)\/(\d+)\/(\d+)\/(\d+)$/.exec(field);
      if (!m) return null;
      const mm=Number(m[1]), status=Number(m[2]);
      targets.push({mm,status,signal:Number(m[3])/10,ambient:Number(m[4])/10,
        time:status===0 && mm>=0 ? roundTrip(mm) : null});
    }
    return {seq:Number(seq),tick:Number(tick),code:Number(code),targets};
  }
  function summarize(raw) {
    const readings=[];
    let validFrames=0;
    for (const f of raw) {
      if(f.code!==0) continue;
      const accepted=f.targets.filter(t=>t.status===0 && t.mm>=20 && t.mm<8000);
      if(accepted.length) validFrames++;
      readings.push(...accepted);
    }
    readings.sort((a,b)=>a.mm-b.mm);
    const groups=[];
    for(const t of readings){
      const last=groups.at(-1);
      if(!last || t.mm-last.at(-1).mm>12) groups.push([t]);
      else last.push(t);
    }
    const base={frames:validFrames,avg:raw.length,clusters:groups.length,selected:0,
      targets:raw.at(-1)?.targets??[],trip:null,one:null,spread:null,signal:null};
    if(!groups.length)return base;
    const qualified=groups.filter(g=>g.length>=Math.max(1,Math.floor(validFrames/2)));
    const meanSignal=g=>g.reduce((a,t)=>a+t.signal,0)/g.length;
    while(qualified.length>1 && meanSignal(qualified.at(-1))*128<meanSignal(qualified.at(-2))) qualified.pop();
    const g=qualified.at(-1)??groups.reduce((a,b)=>a.length>=b.length?a:b);
    const trim=Math.floor(g.length/4), used=g.slice(trim,g.length-trim);
    const trip=roundTrip(used.reduce((a,t)=>a+t.mm,0)/used.length);
    return {...base,selected:g.length,trip,one:trip/2,spread:roundTrip(g.at(-1).mm-g[0].mm),signal:meanSignal(g)};
  }  function fit(points) {
    if (points.length < 2) throw Error("请先记录至少两个不同位置。");
    const n = points.length;
    const x = points.reduce((s,p)=>s+p.x,0)/n, y = points.reduce((s,p)=>s+p.trip,0)/n;
    let xx=0, xy=0, yy=0;
    for (const p of points) {
      xx+=(p.x-x)**2; xy+=(p.x-x)*(p.trip-y); yy+=(p.trip-y)**2;
    }
    if (!xx || xy<=0) throw Error("需要不同的尺量位置，且拟合斜率应为正。");
    const slope=xy/xx, speed=2e10/slope;
    return {slope, intercept:y-slope*x, speed, error:100*(speed/c-1), r2:xy**2/(xx*yy)};
  }
  function equalTime(L, materialX, airX, airSpeed) {
    if (!(L>0) || ![L,materialX,airX].every(Number.isFinite)) return null;
    const n=1+(airX-materialX)/L;
    if (!(n>0) || !Number.isFinite(n)) return null;
    const speed=airSpeed/n;
    return {n,speed:airSpeed>0 && Number.isFinite(speed) ? speed : null};
  }
  return {parseFrame,summarize,fit,equalTime};
})();
