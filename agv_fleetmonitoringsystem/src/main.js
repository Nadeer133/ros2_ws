import mqtt from 'mqtt';
import './style.css';
const $ = id => document.getElementById(id);
const base = 'fleet/agv_001/';
const fields = {
 health:['AGV_Health','AGV_Lidar_PrimChannel','AGV_Lidar_SecChannel','AGV_Active_LidarChannel'],
 navigation:['AGV_Navigation_Status','AGV_Vehicle_Status','AGV_Destination_Position_x','AGV_Destination_Position_y','AGV_Distance_Remaining'],
 telemetry:['AGV_Linear_Velocity','AGV_Angular_Velocity','AGV_Current_Position_x','AGV_Current_Position_y','AGV_Steering_Angle_Left','AGV_Steering_Angle_Right']
};
const data = {}, received = {};
let connected=false, last=0, ever=false, pending=false, previous={}, lastOnline=false;
const client=mqtt.connect('ws://127.0.0.1:9001/mqtt',{clientId:'agv_dashboard_'+Math.random().toString(16).slice(2),clean:true,reconnectPeriod:1500,connectTimeout:5000,queueQoSZero:false});
function event(message){const list=$('events');if(!list.querySelector('time'))list.replaceChildren();const li=document.createElement('li'),time=document.createElement('time');time.textContent=new Date().toLocaleTimeString();li.append(time,document.createTextNode(message));list.prepend(li);while(list.children.length>40)list.lastChild.remove();}
function reset(){last=0;for(const k of Object.keys(data)){delete data[k];delete received[k];}previous={};}
client.on('connect',()=>{connected=true;reset();$('broker').textContent='Broker connected · WebSocket';client.subscribe({[base+'health']:{qos:1},[base+'navigation']:{qos:1},[base+'telemetry']:{qos:0}},err=>{if(err)event('Subscription failed: '+err.message);});render();});
client.on('close',()=>{connected=false;reset();$('broker').textContent='Broker disconnected · retrying';render();});
client.on('error',()=>{$('broker').textContent='Broker connection error';});
client.on('message',(topic,payload,packet)=>{const k=topic.slice(base.length);if(!topic.startsWith(base)||!Object.hasOwn(fields,k)||packet.retain)return;try{const obj=JSON.parse(payload.toString());if(!obj||!fields[k].every(f=>Object.hasOwn(obj,f)))return;data[k]=obj;received[k]=Date.now();if(k==='telemetry'){if(!fields[k].every(f=>typeof obj[f]==='number'&&Number.isFinite(obj[f])))return;last=Date.now();ever=true;}render();}catch{/* Ignore malformed packets, including old practice messages. */}});
const live=()=>connected&&last>0&&Date.now()-last<3000;
const fresh=k=>live()&&received[k]&&Date.now()-received[k]<3000?data[k]:{};
const text=(id,v)=>{$(id).textContent=v??'—';};
const norm=v=>typeof v==='string'?v.trim().toUpperCase().replace(/[\s_-]/g,''):'';
const label=v=>typeof v==='string'&&v&&norm(v)!=='UNDEFINED'?v:'—';
const num=(v,unit='',digits=2)=>typeof v==='number'&&Number.isFinite(v)?`${v.toFixed(digits)}${unit?' '+unit:''}`:'—';
const pair=(x,y)=>Number.isFinite(x)&&Number.isFinite(y)?`(${x.toFixed(2)}, ${y.toFixed(2)})`:'—';
function tone(id,value){$(id).classList.remove('good','warn','bad');if(value)$(id).classList.add(value);}
function change(key,value){if(value==='—'||!value)return;if(previous[key]!==value){event(`${key}: ${value}`);previous[key]=value;}}
function render(){const on=live(),h=fresh('health'),n=fresh('navigation'),t=fresh('telemetry');text('online',on?'Telemetry online':ever?'Telemetry offline':'Waiting for telemetry');tone('online',on?'good':ever?'bad':'');text('age',last?`Last packet ${(Math.max(0,Date.now()-last)/1000).toFixed(1)} s ago`:'No current live packets');if(on!==lastOnline){event(on?'Live telemetry established':'Live telemetry lost');lastOnline=on;if(!on)previous={};}
const state=norm(h.AGV_Health),health=label(h.AGV_Health),prim=label(h.AGV_Lidar_PrimChannel),sec=label(h.AGV_Lidar_SecChannel),active=label(h.AGV_Active_LidarChannel);text('health',health==='—'?'UNKNOWN':health);tone('health',state==='NORMAL'?'good':state==='FAILOP'?'warn':state==='ERROR'?'bad':'');text('prim',prim);text('sec',sec);text('active','Active: '+active);for(const [id,v] of [['primary',prim],['secondary',sec]])tone(id,norm(v)==='HEALTHY'?'good':norm(v)==='FAULTY'?'bad':'');text('explain',state==='NORMAL'?'Normal operation · primary channel selected. Secondary remains on standby.':state==='FAILOP'?'Degraded operation · secondary channel available for continued navigation.':state==='ERROR'?'Both channels unavailable · protective stop requested by safety architecture.': 'Waiting for live safety state from the ROS 2 supervisor.');text('output',state==='NORMAL'?'Primary scan path':state==='FAILOP'?'Secondary scan path':state==='ERROR'?'Stop condition':'Awaiting state');
text('nav',label(n.AGV_Navigation_Status));text('motion',label(n.AGV_Vehicle_Status));text('distance',num(n.AGV_Distance_Remaining,'m'));text('position',pair(t.AGV_Current_Position_x,t.AGV_Current_Position_y));text('destination',pair(n.AGV_Destination_Position_x,n.AGV_Destination_Position_y));text('linear',num(t.AGV_Linear_Velocity,'m/s'));text('angular',num(t.AGV_Angular_Velocity,'rad/s'));for(const [id,key,cx] of [['left','AGV_Steering_Angle_Left',45],['right','AGV_Steering_Angle_Right',155]]){const a=t[key];const deg=Number.isFinite(a)?a*180/Math.PI:NaN;text(id,num(deg,'°',1));$(id==='left'?'wheelL':'wheelR').setAttribute('transform',`rotate(${Number.isFinite(deg)?-deg:0} ${cx} 35)`);}
if(on){change('Safety',health);change('Active channel',active);change('Navigation',label(n.AGV_Navigation_Status));change('Motion',label(n.AGV_Vehicle_Status));}document.querySelectorAll('[data-cmd]').forEach(b=>b.disabled=!on||pending||!h.AGV_Health||health==='—');}
document.querySelectorAll('[data-cmd]').forEach(b=>b.addEventListener('click',()=>{if(!live()||pending)return;const cmd=b.dataset.cmd;pending=true;render();text('command','Sending command '+cmd+'…');let done=false;const finish=err=>{if(done)return;done=true;clearTimeout(timer);pending=false;text('command',err?'Delivery uncertain: '+err.message:'Broker acknowledged command '+cmd+'. Observe actual safety and motion response.');event(err?'Command '+cmd+' delivery uncertain':'Broker acknowledged command '+cmd);render();};const timer=setTimeout(()=>finish(new Error('acknowledgement timeout')),5000);client.publish(base+'commands/fault',cmd,{qos:1,retain:false},finish);}));
setInterval(render,250);render();
