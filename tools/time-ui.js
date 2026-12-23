"use strict";
const $ = id => document.getElementById(id);
const show = (id, value) => { $(id).textContent = value; };
const message = text => show("message", text);
const fmt = value => value.toFixed(1);
let mode="live", pending=null, port=null, reader=null, reading=null, busy=false;
let airFit=null, sequence=0, timeOrigin=0;
let streamReady=false, session="", previousSeq=null, missing=0, receivedCount=0;
const recent=[], archive=[], chunk=[];
const windowSize=()=>Number($("windowSize").value);
function logRaw(entry){
  chunk.push(JSON.stringify(entry)+"\n");
  if(chunk.length>=512) archive.push(new Blob(chunk.splice(0)));
}
$("exportFrames").onclick=()=>{
  const url=URL.createObjectURL(new Blob([...archive,...chunk],{type:"application/x-ndjson"}));
  const a=document.createElement("a");
  a.href=url;a.download="tof-"+new Date().toISOString().replace(/:/g,"-")+".jsonl";a.click();
  setTimeout(()=>URL.revokeObjectURL(url),30000);
};
const history=[], mediumHistory=[], air=[];
const storageKey="light.timeLab.records.v1";
const manualKey="light.equalTime.v1";
let displayedTrip=null;
let saved={}, manual={};
try {
  saved=JSON.parse(localStorage.getItem(storageKey)) || {};
  if(Array.isArray(saved.air)) air.push(...saved.air);
  manual=JSON.parse(localStorage.getItem(manualKey)) || {};
} catch {}
function saveRecords(){
  try {localStorage.setItem(storageKey,JSON.stringify({...saved,air}));}
  catch {message("浏览器保存失败，请在关闭页面前导出原始记录。");}
}
$("airSpeed").value=manual.speed??saved.airSpeed??"";
const groups=manual.rows??(saved.equal??[]).map(g=>[g.L,g.material?.x??"",g.air?.x??""]);
if(!groups.length) groups.push(["","",""]);
function updateGroups(){
  const speed=$("airSpeed").valueAsNumber;
  const results=[];
  for(const [index,tr] of Array.from($("mediumRows").rows).entries()){
    const inputs=Array.from(tr.querySelectorAll("input"));
    inputs.forEach((input,column)=>{groups[index][column]=input.value;});
    const result=LightModel.equalTime(...inputs.map(input=>input.valueAsNumber),speed);
    tr.cells[5].textContent=result?result.n.toFixed(5):"—";
    tr.cells[6].textContent=result?.speed?result.speed.toExponential(6):"—";
    if(result) results.push(result);
  }
  const average=key=>results.reduce((sum,r)=>sum+r[key],0)/results.length;
  let summary=results.length ? results.length+" 组 · 平均相对折射率 "+average("n").toFixed(5) : "";
  if(!(speed>0)) summary+="　请填写正的实测空气光速。";
  else if(results.length) summary+="　平均介质光速 "+average("speed").toExponential(6)+" m/s";
  show("mediumResult",summary);
}
function saveGroups(){
  updateGroups();
  try {localStorage.setItem(manualKey,JSON.stringify({speed:$("airSpeed").value,rows:groups}));}
  catch {message("手填数据保存失败，请在关闭前保留表格。");}
}
function renderGroups(){
  $("mediumRows").replaceChildren();
  groups.forEach((values,index)=>{
    const tr=$("mediumRows").insertRow();
    tr.insertCell().textContent=index+1;
    values.slice(0,3).forEach((value,column)=>{
      const input=document.createElement("input");
      input.type="number";input.step="any";input.value=value;
      input.setAttribute("aria-label","第"+(index+1)+"组"+["介质长度","有介质位置","无介质位置"][column]);
      input.oninput=saveGroups;
      tr.insertCell().append(input);
    });
    const reference=document.createElement("strong");
    const capture=document.createElement("button");
    function showReference(){
      const recorded=Number.isFinite(values[3]);
      reference.textContent=recorded?fmt(values[3]):"—";
      capture.textContent=recorded?"重新记录":"记录当前时间";
      capture.className=recorded?"saveTrip":"saveTrip primary";
      capture.setAttribute("aria-label","第"+(index+1)+"组"+capture.textContent);
    }
    capture.disabled=displayedTrip===null;
    capture.onclick=()=>{
      if(displayedTrip===null)return;
      values[3]=displayedTrip;
      showReference();
      saveGroups();
    };
    showReference();
    tr.insertCell(3).append(reference,capture);
    tr.insertCell();tr.insertCell();
    const remove=document.createElement("button");
    remove.textContent="删除";
    remove.onclick=()=>{
      groups.splice(index,1);
      if(!groups.length)groups.push(["","",""]);
      renderGroups();saveGroups();
    };
    tr.insertCell().append(remove);
  });
  updateGroups();
}
$("addGroup").onclick=()=>{
  groups.push(["","",""]);renderGroups();saveGroups();
  $("mediumRows").lastElementChild.querySelector("input").focus();
};
$("airSpeed").oninput=saveGroups;
renderGroups();
function row(parent, values, tag="td") {
  const tr=parent.insertRow();
  for (const value of values) {
    const cell=document.createElement(tag);
    cell.textContent=value;
    tr.append(cell);
  }
}
function render() {
  const med=mode==="medium";
  document.querySelectorAll("[data-mode]").forEach(b=>b.setAttribute("aria-pressed",String(b.dataset.mode===mode)));
  $("mediumPanel").hidden=!med;
  $("experiment").hidden=mode!=="air";
  $("series").hidden=mode!=="live";
  $("windowControl").hidden=med;
  show("tripLabel",med?"最近 32 帧稳定往返时间":"换算往返时间");
  show("graphTitle",med?"32 帧稳定值趋势":mode==="live"?"实时趋势":"位置与往返时间");
  $("windowSize").disabled=Boolean(pending);
  $("undo").disabled=Boolean(pending)||!air.length;
  $("record").disabled=!port||!streamReady||busy||Boolean(pending);
  $("calculate").disabled=Boolean(pending)||air.length<2;
  $("position").disabled=Boolean(pending);
  $("pointHead").replaceChildren();$("points").replaceChildren();
  row($("pointHead"),["点","尺量 x (cm)","往返 (ps)","波动 (ps)","平均信号 (Mcps)"],"th");
  air.forEach((p,i)=>row($("points"),[i+1,p.x,fmt(p.trip),fmt(p.spread),fmt(p.signal)]));
  show("result",airFit?"空气光速 "+airFit.speed.toExponential(5)+" m/s　相对误差 "+airFit.error.toFixed(2)+"%　R² "+airFit.r2.toFixed(4):"");
  show("legend",med?"最近 32 帧按回波聚类并取截尾均值，时间是否相同由你判断。":mode==="live"?"每收到一帧更新一次，曲线显示所选窗口的筛选结果。":"青色 ● 实验点　计算后显示拟合直线");
  liveValues(currentReading());
  draw();
}
function currentReading(){
  if(!recent.length)return null;
  if(mode!=="medium")return LightModel.summarize(recent.slice(-windowSize()));
  const p=LightModel.summarize(recent.slice(-32));
  if(p.avg<32 || p.frames<4 || recent.at(-1).code!==0){
    p.trip=p.one=p.spread=p.signal=null;
  }
  return p;
}
function draw() {
  const canvas=$("graph"), w=canvas.clientWidth, h=canvas.clientHeight;
  if(!w || !h) return;
  const scale=window.devicePixelRatio || 1;
  canvas.width=w*scale;canvas.height=h*scale;
  const ctx=canvas.getContext("2d");ctx.scale(scale,scale);
  const series=$("series").value;
  const pts=mode==="air"?air.map(p=>({x:p.x,y:p.trip})):
    mode==="medium"?mediumHistory:history.map(p=>({x:p.elapsed,y:p[series]}));
  ctx.font="13px Segoe UI, Microsoft YaHei, sans-serif";ctx.fillStyle="#536b78";
  if(!pts.length){ctx.fillText(mode!=="air"?"等待测量数据":"记录一点后显示图线",65,h/2);return;}
  const xs=pts.map(p=>p.x),ys=pts.map(p=>p.y);
  let xmin=Math.min(...xs), xmax=Math.max(...xs), ymin=Math.min(...ys), ymax=Math.max(...ys);
  if(mode==="air" && airFit) {const a=airFit.slope*xmin+airFit.intercept,b=airFit.slope*xmax+airFit.intercept;ymin=Math.min(ymin,a,b);ymax=Math.max(ymax,a,b);}
  const pad=Math.max((ymax-ymin)*0.12,0.5);
  ymin-=pad;ymax+=pad;
  if(xmin===xmax){xmin-=0.5;xmax+=0.5;}
  const X=x=>70+(x-xmin)/(xmax-xmin)*(w-100),Y=y=>h-42-(y-ymin)/(ymax-ymin)*(h-76);
  ctx.fillText(mode==="live"?$("series").selectedOptions[0].textContent:"换算往返时间（ps）",5,17);
  for(let i=0;i<=4;i++) {
    const y=ymin+(ymax-ymin)*i/4, x=xmin+(xmax-xmin)*i/4;
    ctx.strokeStyle="#dce5e8";ctx.beginPath();ctx.moveTo(65,Y(y));ctx.lineTo(w-23,Y(y));ctx.stroke();
    ctx.textAlign="right";ctx.fillText(y.toFixed(1),61,Y(y)+4);
    ctx.textAlign="center";ctx.fillText(x.toFixed(1),X(x),h-23);
  }
  ctx.fillText(mode!=="air"?"接收时间（s）":"尺量位置 x（cm）",w/2,h-3);
  function segment(a,b,color){ctx.strokeStyle=color;ctx.beginPath();ctx.moveTo(X(a.x),Y(a.y));ctx.lineTo(X(b.x),Y(b.y));ctx.stroke();}
  if(mode==="air" && airFit) segment({x:xmin,y:airFit.slope*xmin+airFit.intercept},{x:xmax,y:airFit.slope*xmax+airFit.intercept},"#286c82");
  pts.forEach((p,i)=>{
    if(i && mode!=="air") segment(pts[i-1],p,"#90a7ad");
    ctx.fillStyle="#08746a";
    ctx.beginPath();ctx.arc(X(p.x),Y(p.y),3.4,0,Math.PI*2);ctx.fill();
  });
}
function liveValues(p) {
  const trip=mode==="medium" && Number.isFinite(p?.trip)?p.trip:null;
  if((trip===null)!==(displayedTrip===null)){
    for(const button of $("mediumRows").querySelectorAll(".saveTrip"))button.disabled=trip===null;
  }
  displayedTrip=trip;
  for(const k of ["trip","one","spread","signal"]) show(k,p?.[k]!=null?fmt(p[k]):"—");
  show("sampling","窗口内 "+(p?.avg??"—")+" 帧 · 有效 "+(p?.frames??"—")+" 帧");
  if(mode==="medium" && p && p.avg<32) show("trip","等待 "+p.avg+"/32");
  show("clusters","回波簇 "+(p?.clusters??"—")+" 组 · 选中 "+(p?.selected??"—")+" 个读数");
  show("count",p?"（"+p.targets.length+"）":"");$("targets").replaceChildren();
  p?.targets.forEach((t,i)=>row($("targets"),[i+1,t.time===null?"—":fmt(t.time),fmt(t.signal),t.status===0?"有效":"状态 "+t.status]));
}
function finishRequest() {
  if(pending) clearTimeout(pending.timer);
  pending=null;
}
const sensorErrors = {
  "0":"本批可用样本不足。",
  "-1":"传感器初始化失败，请检查模块供电和接线。",
  "-2":"等待 VL53L4CX 新测量帧超时（单帧等待 1 秒）。若持续出现，请将开发板和传感器一起断电重启。",
  "-3":"读取传感器数据或启动下一帧失败，请检查模块供电、共地及 PB6/PB7 接线。",
  "-4":"本批未获得足够的有效回波，请检查反射板位置和朝向。"
};
function cancelCapture(reason){
  if(!pending)return;
  logRaw({event:"cancel",session,id:pending.id,reason});
  finishRequest();message(reason);render();
}
function storePoint(){
  const {id,x,raw}=pending;
  const stats=LightModel.summarize(raw);
  if(stats.frames<4){cancelCapture("记录点失败：窗口内不足 4 帧有效回波，原始帧可导出。");return;}
  air.push({...stats,x,raw,session,id});
  airFit=null;
  logRaw({event:"point",session,id,side:"point",x,first:raw[0].seq,last:raw.at(-1).seq});
  finishRequest();message("已保存实验点及其原始帧。");saveRecords();render();
}
function received(line) {
  if(line==="RAW,1"){
    streamReady=true;previousSeq=null;recent.length=0;
    message("等待第一帧…");render();return;
  }
  if(line.startsWith("ERROR,unknown: RAW")){
    message("板上运行的是汇总版固件，请烧录逐帧版 HEX。");return;
  }
  if(!streamReady)return;
  if(line.startsWith("REINIT,")){
    recent.length=0;liveValues(null);
    logRaw({event:"reinit",session,line});
    cancelCapture("传感器重新初始化，请稳定装置后重新记录。");
    message(line==="REINIT,0"?"传感器已重新初始化，等待新帧。":"传感器重新初始化失败。");return;
  }
  if(line.startsWith("MARK,")){
    const [,id,seq]=line.split(",");
    if(pending?.id===id && /^\d+$/.test(seq)){
      pending.boundary=Number(seq);pending.nextSeq=(pending.boundary+1)>>>0;pending.armed=true;
      logRaw({event:"mark",session,id,after:pending.boundary,side:pending.side,x:pending.x,
        window:pending.size});
    }
    return;
  }
  const f=LightModel.parseFrame(line);
  if(!f)return;
  if(previousSeq!==null && f.seq!==((previousSeq+1)>>>0)){
    const gap=(f.seq-previousSeq-1)>>>0;
    if(gap<0x80000000)missing+=gap;
    recent.length=0;cancelCapture("记录中出现帧号间断，请重新记录。");
  }
  previousSeq=f.seq;
  receivedCount++;$("exportFrames").disabled=false;
  show("streamStats","已接收 "+receivedCount+" 帧 · 检出缺帧 "+missing);
  logRaw({event:"frame",session,...f});
  recent.push(f);if(recent.length>128)recent.shift();
  const p=LightModel.summarize(recent.slice(-windowSize()));
  const stable=windowSize()===32?p:LightModel.summarize(recent.slice(-32));
  if(stable.avg===32 && stable.frames>=4 && stable.trip!==null && f.code===0){
    mediumHistory.push({x:(performance.now()-timeOrigin)/1000,y:stable.trip});
    if(mediumHistory.length>240)mediumHistory.shift();
  }
  liveValues(mode==="medium"?currentReading():p);
  if(p.trip!==null && f.code===0){
    p.elapsed=(performance.now()-timeOrigin)/1000;
    history.push(p);if(history.length>240)history.shift();
  }
  if(mode!=="air")draw();
  if(pending?.armed){
    /* The first frame after MARK can already have been integrating at the click. */
    if(f.seq!==pending.nextSeq){cancelCapture("记录起点出现缺帧，请重新记录。");return;}
    pending.nextSeq=(f.seq+1)>>>0;
    if(f.seq===((pending.boundary+1)>>>0))return;
    pending.raw.push(f);
    message("记录中："+pending.raw.length+" / "+pending.size+" 帧");
    if(pending.raw.length===pending.size)storePoint();
  } else if(!pending){
    if(f.code!==0)message("逐帧采集（"+f.code+"）："+(sensorErrors[f.code]??"传感器错误。"));
    else if(/^(等待第一帧|逐帧采集|传感器已重新初始化)/.test($("message").textContent))message("");
  }
}async function readLoop(r) {
  const decoder=new TextDecoder();let buffer="";
  try {
    while(true) {
      const {done,value}=await r.read();if(done)break;
      buffer+=decoder.decode(value,{stream:true});
      const lines=buffer.split("\n");buffer=lines.pop();
      if(buffer.length>4096)buffer="";
      lines.forEach(line=>received(line.trim()));
    }
  } finally {r.releaseLock();}
}
async function send(cmd) {
  const w=port.writable.getWriter();
  try {await w.write(new TextEncoder().encode(cmd+"\n"));}finally{w.releaseLock();}
}
function resetLink() {
  cancelCapture("串口断开，未完成的点已取消。");
  streamReady=false;previousSeq=null;recent.length=0;
  port=null;reader=null;reading=null;history.length=0;mediumHistory.length=0;
  liveValues(null);show("link","串口未连接");show("connect","连接串口");render();
}
$("connect").onclick=async()=>{
  if(busy)return;
  busy=true;$("connect").disabled=true;
  try {
    if(port) {
      await reader.cancel();await reading;await port.close();resetLink();message("已断开，实验点保留在本页。");
    } else {
      if(!navigator.serial) throw Error("请用桌面版 Edge 或 Chrome 打开本地页面。");
      const chosen=await navigator.serial.requestPort();await chosen.open({baudRate:115200});
      session=new Date().toISOString();logRaw({event:"connect",session});
      port=chosen;reader=port.readable.getReader();timeOrigin=performance.now();
      reading=readLoop(reader).catch(e=>message("串口读取中断："+e.message)).finally(async()=>{
        if(port===chosen && !busy){try{await chosen.close();}catch{} resetLink();message("串口已断开，请重新连接。");}
      });
      await send("RAW");show("link","串口已连接 · 115200");show("connect","断开串口");if(!streamReady)message("正在请求逐帧数据…");
    }
  }catch(e){
    if(port){try{await reader?.cancel();await reading;await port.close();}catch{} resetLink();}
    message(e.name==="NotFoundError"?"未选择串口。":e.message);
  }finally{busy=false;$("connect").disabled=false;render();}
};
async function capture() {
  if(!port || !streamReady || pending)return;
  const x=$("position").valueAsNumber;
  if(!Number.isFinite(x)||x<0){message("请填写非负的尺量位置 x。");$("position").focus();return;}
  const id=String(++sequence);
  const size=windowSize();
  pending={id,x,side:"point",size,raw:[],armed:false,timer:setTimeout(()=>{
    cancelCapture("记录超时，请检查连接后重试。");
  },(size+5)*1500)};
  render();message("正在采集新的一批回波…");
  try {await send("MARK "+id);}catch(e){finishRequest();message(e.message);render();}
}
$("record").onclick=capture;
$("calculate").onclick=()=>{
  try {airFit=LightModel.fit(air);message("计算完成。");render();}
  catch(e){message(e.message);}
};
$("undo").onclick=()=>{
  air.pop();airFit=null;
  message("已撤销最后一个记录点。");saveRecords();render();
};
document.querySelectorAll("[data-mode]").forEach(b=>b.onclick=()=>{mode=b.dataset.mode;render();});
$("windowSize").onchange=()=>{history.length=0;liveValues(recent.length?LightModel.summarize(recent.slice(-windowSize())):null);draw();};
$("series").onchange=draw;
new ResizeObserver(draw).observe($("graph"));render();
