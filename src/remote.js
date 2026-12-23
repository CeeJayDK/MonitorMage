'use strict';
const el=id=>document.getElementById(id);
let token=sessionStorage.getItem('pair')||'',pending=[],busy=false,active='',lastState=null;
function unpair(){
 token='';sessionStorage.removeItem('pair');pending=[];lastState=null;
 el('controls').hidden=el('power').hidden=true;el('pair').hidden=false;
}
function enqueue(cmd,arg=''){
 if(cmd==='status'&&(busy||pending.length))return;
 if(cmd==='set'&&pending.length&&pending[pending.length-1][0]==='set'&&pending[pending.length-1][1].split(' ')[0]===arg.split(' ')[0])pending.pop();
 pending.push([cmd,arg]);pump();
}
async function pump(){
 if(busy||!pending.length)return;
 busy=true;const [cmd,arg]=pending.shift();
 const controller=new AbortController();
 const timeout=setTimeout(()=>controller.abort(),10000);
 try{
  const res=await fetch('/control',{method:'POST',headers:{'Content-Type':'text/plain','X-MonitorMage':token||'pair'},body:cmd+'\n'+arg,signal:controller.signal});
  if(res.status===403){unpair();throw Error('Pair again using the code on the PC.');}
  const data=await res.json();
  if(!data.ok)throw Error(data.error||'Try again.');
  el('notice').textContent='';
  if(cmd==='pair'){token=data.token;sessionStorage.setItem('pair',token);el('code').value='';pending.push(['status','']);}
  else show(data);
 }catch(e){el('notice').textContent=e.message;pending=[];}
 finally{clearTimeout(timeout);busy=false;pump();}
}
function replaceOptions(parent,items){
 parent.textContent='';
 for(const item of items)parent.appendChild(item);
}
function choose(select,names,selected){
 const key=JSON.stringify(names);
 if(select.dataset.list!==key){replaceOptions(select,names.map(name=>new Option(name,name)));select.dataset.list=key;}
 if(select.value!==selected)select.value=selected;
}
const sliders=[['contrast','Contrast',-50,50],['pivot','Pivot',20,80],['shadows','Shadows',-50,50],['highlights','Highlights',-50,50],['saturation','Saturation',0,300],['warmth','Warmth',-50,50]];
function value(id,v,on){el(id+'Out').textContent=(on?'':'Off · ')+(['contrast','shadows','highlights'].includes(id)&&v>0?'+':'')+v+(id==='warmth'?'':'%');}
for(const [id,title,min,max] of sliders){
 const label=document.createElement('label'),out=document.createElement('output'),input=document.createElement('input');
 label.htmlFor=id;label.textContent=title;out.id=id+'Out';label.append(out);
 Object.assign(input,{id,type:'range',min,max});el('sliders').insertBefore(label,el('autosave'));el('sliders').insertBefore(input,el('autosave'));
 input.oninput=()=>{active=id;value(id,input.value,true);enqueue('set',id+' '+input.value);};
 input.onchange=input.onblur=()=>{active='';};
}
function show(s){
 el('pair').hidden=true;el('controls').hidden=el('power').hidden=false;
 el('display').textContent=s.display;el('power').textContent=s.power?'Power on':'Power off';
 el('power').setAttribute('aria-pressed',s.power);el('bypass').textContent=s.bypass?'Resume look':'Bypass look';
 el('bypass').setAttribute('aria-pressed',s.bypass);
 el('dirty').textContent=s.paused?'Paused by profile':s.dirty?'Unsaved changes':'';
 choose(el('look'),s.looks.includes(s.look)?s.looks:[s.look,...s.looks],s.look);
 choose(el('profile'),['Follow PC',...s.profiles],s.pinned?s.selectedProfile:'Follow PC');
 el('current').textContent='Active · '+s.profile;
 el('autosave').textContent=s.autosave?'Autosave on · Changes update saved looks':'Autosave off · Save edits on your PC';
 if(!lastState||JSON.stringify([s.favorites,s.look])!==JSON.stringify([lastState.favorites,lastState.look])){
  const buttons=s.favorites.map(name=>{const b=document.createElement('button');b.textContent=name;b.onclick=()=>enqueue('look',name);b.setAttribute('aria-pressed',s.look===name);return b;});
  replaceOptions(el('fav'),buttons);
 }
 for(const [id] of sliders)if(active!==id&&!pending.some(([c,a])=>c==='set'&&a.startsWith(id+' '))){el(id).value=s[id];value(id,s[id],(id+'On' in s?s[id+'On']:s.contrastOn));}
 lastState=s;
}
document.querySelector('form').onsubmit=e=>{e.preventDefault();enqueue('pair',el('code').value);};
el('power').onclick=()=>enqueue('power',lastState.power?'off':'on');
el('bypass').onclick=()=>enqueue('bypass',lastState.bypass?'off':'on');
el('next').onclick=()=>enqueue('next-look');el('previous').onclick=()=>enqueue('previous-look');
el('look').onchange=e=>enqueue('look',e.target.value);
el('profile').onchange=e=>e.target.selectedIndex?enqueue('profile',e.target.value):enqueue('profile-auto');
if(token)enqueue('status');
setInterval(()=>{if(token&&!document.hidden)enqueue('status');},1500);
