package music.gibgob.link;

import android.app.*;
import android.content.*;
import android.graphics.*;
import android.graphics.drawable.GradientDrawable;
import android.media.midi.*;
import android.net.Uri;
import android.os.*;
import android.view.*;
import android.widget.*;
import java.util.*;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.*;

public final class Link extends Activity {
    static final int PAPER=0xfff6f2ff, DIM=0xffc7bed8, GOLD=0xffffd477, MINT=0xff76e9ce, RED=0xffff8c81;
    final Handler ui=new Handler(Looper.getMainLooper());
    final ExecutorService io=Executors.newSingleThreadExecutor();
    LinearLayout body, live, edit, files;
    TextView status, meter, counts, session, knob, amount, fileState;
    ProgressBar bar;
    SeekBar seek;
    Button connect, play, stop, apply;
    Spinner part;
    Card card;
    MidiManager manager;
    MidiDevice device;
    MidiInputPort tx;
    MidiOutputPort rx;
    volatile int generation;
    Direct direct;
    boolean raw;
    String fw="";
    TextView devices;
    int slot, param, key, high, late, samples;
    int[] skipped=new int[3];
    long last, began;
    boolean active, ready, scanning;
    String worst="", current="";
    int dp(int n){return Math.round(n*getResources().getDisplayMetrics().density);}
    GradientDrawable bg(int color,int r){
        GradientDrawable g=new GradientDrawable();g.setColor(color);g.setCornerRadius(dp(r));return g;
    }
    LinearLayout box(LinearLayout parent,boolean row){
        LinearLayout l=new LinearLayout(this);
        l.setOrientation(row?0:1);
        if(parent!=null)parent.addView(l,new LinearLayout.LayoutParams(-1,-2));
        return l;
    }
    TextView label(LinearLayout parent,String text,int size,int color){
        TextView t=new TextView(this);
        t.setTextSize(size);t.setTextColor(color);t.setText(text);t.setPadding(0,dp(6),0,dp(6));
        if(size>=22)t.setTypeface(Typeface.DEFAULT_BOLD);
        parent.addView(t);return t;
    }
    Button button(LinearLayout l,String text,Runnable action){
        Button b=new Button(this);b.setText(text);b.setAllCaps(false);
        b.setTextColor(PAPER);b.setBackground(bg(0xff403459,14));b.setTextSize(15);
        b.setPadding(dp(6),dp(10),dp(6),dp(10));b.setOnClickListener(v->action.run());
        LinearLayout.LayoutParams p=l.getOrientation()==0?new LinearLayout.LayoutParams(0,-2,1):new LinearLayout.LayoutParams(-1,-2);
        p.setMargins(dp(2),dp(5),dp(2),dp(5));l.addView(b,p);return b;
    }
    void page(LinearLayout page){
        for(LinearLayout l:new LinearLayout[]{live,edit,files})l.setVisibility(l==page?View.VISIBLE:View.GONE);
        if(page==edit)readParam();
    }
    public void onCreate(Bundle b){
        super.onCreate(b);
        direct=new Direct(this);
        manager=getSystemService(MidiManager.class);
        ScrollView scroll=new ScrollView(this);
        scroll.setBackgroundColor(0xff171322);
        scroll.setOnApplyWindowInsetsListener((v,i)->{v.setPadding(0,i.getSystemWindowInsetTop(),0,i.getSystemWindowInsetBottom());return i;});
        body=box(null,false);body.setPadding(dp(18),dp(16),dp(18),dp(24));scroll.addView(body);setContentView(scroll);
        label(body,"GIBGOB   /   LINK 4     •     MINI",14,GOLD);
        status=label(body,"",15,DIM);
        connect=button(body,"Connect Mini",()->{if(card.busy)toast("Wait for the copy to finish.");else if(active)close();else find();});
        devices=label(body,direct.info(),14,DIM);
        button(body,"USB check / direct link",()->{
            devices.setText(direct.info());
            if(active||card.busy){toast("Disconnect or finish the copy first.");return;}
            if(direct.mini()==null){toast("No Mini detected. Check USB data cable.");return;}
            if(direct.camera(direct.mini())){rawStart();return;}
            new AlertDialog.Builder(this).setTitle("Try direct MIDI?")
              .setMessage("Use if normal Connect fails. This takes over the Mini MIDI port from other apps until you unplug. Audio stays with Android.")
              .setPositiveButton("Connect",(d,i)->rawStart()).setNegativeButton("Cancel",null).show();
        });
        LinearLayout tabs=box(body,true);
        button(tabs,"Monitor",()->page(live));button(tabs,"Synth",()->page(edit));button(tabs,"Files",()->page(files));
        live=box(body,false);edit=box(body,false);files=box(body,false);
        label(live,"PEAK AUDIO LOAD   /   LAST ~2 SEC",13,DIM);
        meter=label(live,"—",46,MINT);
        bar=new ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal);
        bar.setMax(120);live.addView(bar,new LinearLayout.LayoutParams(-1,dp(14)));
        counts=label(live,"Select Camera 12M on 0.72m. Plug in before powering on and decline card reader mode. Tap Connect Mini and allow USB access.",16,PAPER);
        LinearLayout row=box(live,true);
        play=button(row,"Play pattern",()->send(1,0,0,0));stop=button(row,"Stop",()->send(2,0,0,0));
        session=label(live,"No session yet",15,DIM);
        button(live,"Share report…",this::share).setTextColor(GOLD);
        button(live,"Reset session",this::reset);
        label(live,"Reports stay here until you share or copy one. Keep this screen open while reproducing a crackle.",14,DIM);
        label(edit,"Synth editor",26,PAPER);
        label(edit,"Choose a part. Read its current setting before changing it. Changes affect the open patch. Save on the Mini to keep them.",15,DIM);
        part=new Spinner(this);
        part.setAdapter(new ArrayAdapter<String>(this,android.R.layout.simple_spinner_dropdown_item,new String[]{"Synth 1","Synth 2","Synth 3"}));
        edit.addView(part,new LinearLayout.LayoutParams(-1,dp(56)));
        knob=label(edit,"Connect to read",20,GOLD);
        amount=label(edit,"—",22,PAPER);
        seek=new SeekBar(this);seek.setMax(127);edit.addView(seek,new LinearLayout.LayoutParams(-1,dp(56)));
        seek.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener(){
            public void onProgressChanged(SeekBar s,int i,boolean user){amount.setText(Math.round(i*100f/127)+"%");}
            public void onStartTrackingTouch(SeekBar s){}
            public void onStopTrackingTouch(SeekBar s){}
        });
        row=box(edit,true);
        button(row,"Previous",()->{param=Math.max(0,param-1);readParam();});
        button(row,"Read",this::readParam);
        button(row,"Next",()->{param=Math.min(127,param+1);readParam();});
        apply=button(edit,"Apply setting",()->{
            if(key!=0){send(6+slot,param,seek.getProgress(),key);invalidateParam("Waiting for Mini…");}
        });
        part.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener(){
            public void onNothingSelected(AdapterView<?> v){}
            public void onItemSelected(AdapterView<?> v,View w,int i,long id){slot=i;param=0;readParam();}
        });
        card=new Card(this);
        label(files,"Mini   /   0.72m Camera Link",24,PAPER);
        label(files,"Stop playback and save first. Use USB storage mode or a card reader. Choose the named folder on the Mini card when prompted.",15,DIM);
        fileState=label(files,"Ready • Updates require confirmation on the Mini.",16,GOLD);
        button(files,"Back up Projects to a ZIP",()->card.pick(10));
        button(files,"Copy firmware to Firmware",()->card.pick(11));
        button(files,"Choose synths for Synths",card::choose);
        button(files,"Find newer builds on GitHub ↗",()->open("https://github.com/gibbogoblo/tracker-ce-gibgob/actions?query=branch%3Acodex%2Fgibgob-link+is%3Asuccess"));
        label(files,"Existing files are kept. Eject safely before leaving storage mode. For monitoring, return to normal USB MIDI mode.",14,DIM);
        close();page(live);
    }
    void open(String url){
        try{startActivity(new Intent(Intent.ACTION_VIEW,Uri.parse(url)));}catch(Exception e){toast("Open GitHub in your browser.");}
    }
    void toast(String msg){Toast.makeText(this,msg,Toast.LENGTH_LONG).show();}
    void invalidateParam(String msg){key=0;knob.setText(msg);seek.setEnabled(false);apply.setEnabled(false);apply.setAlpha(.45f);amount.setText("—");}
    void readParam(){invalidateParam(ready?"Reading…":"Connect to read");if(ready)send(3+slot,param,0,0);}
    void gate(boolean ok){
        ready=ok;
        for(Button b:new Button[]{play,stop}){b.setEnabled(ok);b.setAlpha(ok?1:.45f);}
        if(!ok)invalidateParam("Connect to read");
    }
    void close(){
        generation++;raw=false;active=false;gate(false);last=0;
        ui.removeCallbacks(poll);connect.setText("Connect Mini");status.setText("Offline   /   USB");
        bar.setProgress(0);meter.setText("—");
        if(samples>0)counts.setText("Disconnected. Session report retained.");
        MidiInputPort a=tx;MidiOutputPort b=rx;MidiDevice c=device;tx=null;rx=null;device=null;
        io.execute(()->{direct.closeCamera();for(java.io.Closeable p:new java.io.Closeable[]{a,b,c})if(p!=null)try{p.close();}catch(Exception ignored){}});
    }
    final Runnable scanUsb=new Runnable(){
        public void run(){
            if(!ready)devices.setText(direct.info());
            ui.postDelayed(this,1250);
        }
    };
    protected void onStart(){super.onStart();ui.post(scanUsb);}
    protected void onStop(){ui.removeCallbacks(scanUsb);super.onStop();if(active)close();}
    protected void onResume(){super.onResume();devices.setText(direct.info());}
    protected void onDestroy(){unregisterReceiver(direct);io.shutdown();super.onDestroy();}
    void rawStart(){
        close();active=true;raw=true;connect.setText("Disconnect");
        int gen=generation;
        try{direct.request(gen);}catch(Exception e){problem(gen,"USB access failed.");}
        ui.postDelayed(()->{if(!ready)fail(gen);},20000);
    }
    void find(){
        status.setText("Looking for Mini…");
        devices.setText(direct.info());
        if(direct.camera(direct.mini())){rawStart();return;}
        if(manager==null){status.setText("Android MIDI unavailable. Try direct MIDI.");return;}
        List<MidiDeviceInfo> options=new ArrayList<>();List<String> names=new ArrayList<>();
        for(MidiDeviceInfo info:manager.getDevices()){
            if(info.getType()==MidiDeviceInfo.TYPE_USB && info.getInputPortCount()>0 && info.getOutputPortCount()>0){
                options.add(info);names.add(info.getProperties().getString(MidiDeviceInfo.PROPERTY_NAME,"USB MIDI "+info.getId()));
            }
        }
        if(options.isEmpty()){
            status.setText(direct.mini()!=null?"Android MIDI missing. Try direct MIDI.":"No MIDI device. Check the USB readout on the Mini.");
            toast(status.getText().toString());return;
        }
        android.hardware.usb.UsbDevice mini=direct.mini();
        if(options.size()==1&&mini!=null){
            MidiDeviceInfo info=options.get(0);
            if(mini.equals(info.getProperties().getParcelable(MidiDeviceInfo.PROPERTY_USB_DEVICE))){attach(info);return;}
        }
        new AlertDialog.Builder(this).setTitle("Select your Tracker Mini").setItems(names.toArray(new String[0]),(d,i)->attach(options.get(i))).show();
    }
    void problem(int gen,String msg){if(gen==generation){close();status.setText(msg);devices.setText(direct.info());toast(msg);}}
    void fail(int gen){problem(gen,raw?"No USB reply. Check 0.72m and Camera 12M.":"No reply. Check Link firmware or try direct MIDI.");}
    void attach(MidiDeviceInfo info){
        close();int gen=generation;active=true;connect.setText("Disconnect");status.setText("Checking Link firmware…");
        ui.postDelayed(()->{if(!ready)fail(gen);},5000);
        try { manager.openDevice(info,d->{
            if(gen!=generation){if(d!=null)try{d.close();}catch(Exception ignored){}return;}
            if(d==null){fail(gen);return;}
            device=d;
            try{tx=d.openInputPort(0);rx=d.openOutputPort(0);}
            catch(RuntimeException e){problem(gen,"MIDI port unavailable. Try direct MIDI.");return;}
            if(tx==null||rx==null){fail(gen);return;}
            Wire wire=new Wire(msg->ui.post(()->{if(gen==generation)receive(msg);}));
            rx.connect(new MidiReceiver(){public void onSend(byte[] data,int offset,int size,long time){wire.receive(data,offset,size);}});
            began=SystemClock.elapsedRealtime();ui.post(poll);
        },ui); } catch(RuntimeException e){problem(gen,"Cannot open MIDI. Try direct MIDI.");}
    }
    Runnable poll=new Runnable(){public void run(){
        if(!active)return;
        long age=SystemClock.elapsedRealtime()-(last==0?began:last);
        if(age>4000){fail(generation);return;}
        if(age>1600&&ready){gate(false);status.setText("Waiting for Mini…");meter.setText("—");bar.setProgress(0);}
        send(0,0,0,0);ui.postDelayed(this,650);
    }};
    void send(int op,int i,int value,int token){
        MidiInputPort p=tx;int gen=generation;if((p==null&&!raw)||(!ready&&op!=0))return;
        byte[] bytes=Wire.request(op,i,value,token);
        io.execute(()->{try{if(gen!=generation)return;if(p!=null)p.send(bytes,0,bytes.length);else if(!direct.write(gen,bytes))ui.post(()->fail(gen));}catch(Exception e){ui.post(()->fail(gen));}});
    }
    void receive(byte[] d){
        int op=d[5];
        if(op>=3){
            if(!ready||(op-3)%3!=slot||d[6]!=param)return;
            int k=Wire.number(d,8);
            if(k==0){invalidateParam("#"+(param+1)+" unavailable • try Read or Previous");return;}
            key=k;knob.setText("#"+(param+1)+"   "+new String(d,10,25,StandardCharsets.US_ASCII).trim());
            seek.setProgress(d[7]);amount.setText(Math.round(d[7]*100f/127)+"%");seek.setEnabled(true);
            apply.setEnabled(true);apply.setAlpha(1);return;
        }
        if(d[20]!=72||(d[21]!=5&&d[21]!=6))return;
        fw=d[21]==5?"0.72e":d[23]==13?"0.72m":d[23]==12?"0.72L":d[23]==11?"0.72k":d[23]==10?"0.72j":d[23]==9?"0.72i":d[23]==8?"0.72h":d[23]==7?"0.72g":"0.72f";
        if(!ready||samples%5==0)devices.setText(direct.info()+(d[21]==5?"\nUse 0.72m and Camera 12M.":d[22]==5?"\nCamera 12M • USB controls":d[22]==7?"\nLink 12M":d[22]==6?"\nPhone 12M":d[22]==2?"\nStereo mic mode":"\nFor video use Camera 12M."));
        last=SystemClock.elapsedRealtime();
        if(!ready){gate(true);if(edit.getVisibility()==View.VISIBLE)readParam();}
        status.setText("Mini "+fw+(raw?" direct":"")+"   •   "+(d[18]==1?"Playing":"Stopped"));
        int blocks=Wire.number(d,16);
        if(d[19]!=0||blocks==0){meter.setText("—");bar.setProgress(0);counts.setText("Waiting for audio. Close Help on the Mini.");return;}
        int peak=Wire.number(d,6), missed=Wire.number(d,8);
        int color=peak>=100?RED:peak>=85?GOLD:MINT;
        meter.setText(peak+"%");meter.setTextColor(color);bar.setProgressTintList(android.content.res.ColorStateList.valueOf(color));bar.setProgress(peak);
        int[] held=new int[3];
        for(int i=0;i<3;i++){held[i]=Wire.number(d,10+2*i);skipped[i]=Math.max(skipped[i],held[i]);}
        current=missed+" late of "+blocks+" blocks\nSynth 1 / 2 / 3 held back   "+Arrays.toString(held);
        counts.setText(current);
        if(samples==0||peak>high)worst=current;
        samples++;high=Math.max(high,peak);late=Math.max(late,missed);
        session.setText("Session peak "+high+"%   •   Most late in one window "+late);
    }
    void reset(){samples=high=late=0;Arrays.fill(skipped,0);worst=current="";session.setText("No session yet");}
    void share(){
        if(samples==0){toast("Connect and play a pattern first.");return;}
        String report="GibGob Link • Tracker Mini "+fw+" • Android "+Build.VERSION.RELEASE+
          "\n"+samples+" readings, overlapping ~2 second windows.\nPeak "+high+"%\nAt peak: "+worst+
          "\nMax late per window: "+late+"\nMax holds per window by part: "+Arrays.toString(skipped)+
          "\nLast reading: "+current+"\nPlease help diagnose this session.";
        new AlertDialog.Builder(this).setTitle("Session report").setMessage(report)
            .setPositiveButton("Share…",(d,i)->startActivity(Intent.createChooser(new Intent(Intent.ACTION_SEND)
              .setType("text/plain").putExtra(Intent.EXTRA_TEXT,report),"Share report")))
            .setNeutralButton("Copy",(d,i)->{getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("Mini",report));toast("Paste into this ChatGPT conversation.");})
            .setNegativeButton("Cancel",null).show();
    }
    protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(result==RESULT_OK && data!=null&&data.getData()!=null)card.selected(request,data.getData());
    }
}
