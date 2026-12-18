(() => {
  const $ = id => document.getElementById(id);
  const profile = $('profile'), keyInput = $('key'), ctxInput = $('context');
  const outputLength = $('output-length'), deriveButton = $('derive');
  let wasm = null, lastOutput = null;
  const profiles = [16, 32, 64, 128, 256];
  const toHex = bytes => Array.from(bytes, x => x.toString(16).padStart(2, '0')).join('');
  const fromHex = text => {
    const compact = text.replace(/\s+/g, '');
    if (!/^(?:[0-9a-fA-F]{2})*$/.test(compact)) throw new Error('Hexadecimal input must contain complete byte pairs.');
    return Uint8Array.from(compact.match(/.{2}/g) || [], x => parseInt(x, 16));
  };
  const decodeContext = () => $('context-format').value === 'hex'
    ? fromHex(ctxInput.value) : new TextEncoder().encode(ctxInput.value);
  const hamming = (a,b) => { let n=0; for(let i=0;i<a.length;i++){let x=a[i]^b[i]; while(x){n+=x&1;x>>=1;}} return n; };
  function deriveBytes(key, context, length) {
    const k=wasm._malloc(key.length), c=context.length?wasm._malloc(context.length):0, o=length?wasm._malloc(length):0;
    try {
      wasm.HEAPU8.set(key,k); if(context.length) wasm.HEAPU8.set(context,c);
      if(!wasm._mutavex_demo_derive(k,key.length,c,context.length,o,length)) throw new Error('The native derivation rejected these inputs.');
      return length ? wasm.HEAPU8.slice(o,o+length) : new Uint8Array();
    } finally { if(k) wasm._free(k); if(c) wasm._free(c); if(o) wasm._free(o); }
  }
  function readKey() {
    const key=fromHex(keyInput.value), need=Number(profile.value);
    if(key.length!==need) throw new Error(`The selected profile requires exactly ${need} key bytes; received ${key.length}.`);
    return key;
  }
  function refresh() { $('state-size').textContent=`${Math.max(16, 2*(Number(profile.value)/4))} words · ${Math.max(16, 2*(Number(profile.value)/4))*32} bits`; $('stages').textContent=`${2*Math.log2(Math.max(16,2*(Number(profile.value)/4)))} per permutation`; }
  function makeExample(length) { return Uint8Array.from({length},(_,i)=>(i*29+17)&255); }
  $('example').onclick=()=>{keyInput.value=toHex(makeExample(Number(profile.value)));$('status').textContent='Example key loaded.';};
  $('random').onclick=()=>{const key=new Uint8Array(Number(profile.value));crypto.getRandomValues(key);keyInput.value=toHex(key);$('status').textContent='Random key generated locally.';};
  profile.onchange=refresh;
  $('reset').onclick=()=>{keyInput.value='';ctxInput.value='';$('output').value='';$('comparison').textContent='';$('latency').textContent='—';$('blocks').textContent='—';$('status').textContent=wasm?'Ready.':'Loading WebAssembly module…';lastOutput=null;$('copy').disabled=true;$('repeat').disabled=true;$('flip').disabled=true;};
  deriveButton.onclick=()=>{
    try {
      const key=readKey(), context=decodeContext(), length=Number(outputLength.value);
      if(!Number.isInteger(length)||length<0||length>4096) throw new Error('Output length must be an integer from 0 through 4096 bytes.');
      const start=performance.now(), result=deriveBytes(key,context,length), elapsed=performance.now()-start;
      $('output').value=toHex(result);$('latency').textContent=`${elapsed.toFixed(3)} ms`;$('blocks').textContent=String(Math.ceil(length/32));$('status').textContent='Derivation completed locally.';$('comparison').textContent='';lastOutput={key,context,length,result};$('copy').disabled=!length;$('repeat').disabled=false;$('flip').disabled=false;
    } catch(e) {$('status').textContent=e.message;$('comparison').textContent='';}
  };
  $('copy').onclick=async()=>{
    const text=$('output').value;
    try { if(navigator.clipboard&&window.isSecureContext){await navigator.clipboard.writeText(text);$('status').textContent='Output copied.';return;} } catch {}
    const area=$('output');area.focus();area.select();
    if(document.execCommand('copy')) $('status').textContent='Output copied.';
    else $('status').textContent='Clipboard access is unavailable; select and copy the output manually.';
  };
  $('repeat').onclick=()=>{if(!lastOutput)return;const again=deriveBytes(lastOutput.key,lastOutput.context,lastOutput.length);$('comparison').textContent=again.every((x,i)=>x===lastOutput.result[i])?'Repeated derivation matches byte-for-byte.':'Unexpected mismatch on repeated derivation.';};
  $('flip').onclick=()=>{if(!lastOutput)return;const changed=lastOutput.key.slice();changed[0]^=1;const next=deriveBytes(changed,lastOutput.context,lastOutput.length);$('comparison').textContent=`One-bit key change: ${hamming(lastOutput.result,next)} of ${8*next.length} output bits changed (observation only, not a security test).`;};
  refresh();
  if(typeof MutavexModule!=='function') {$('status').textContent='WebAssembly loader is unavailable. Serve this directory over HTTP or HTTPS.';return;}
  MutavexModule().then(m=>{wasm=m;deriveButton.disabled=false;$('status').textContent='Ready. Computation stays in this browser.';}).catch(e=>{$('status').textContent=`Unable to load WebAssembly: ${e.message}`;});
})();
