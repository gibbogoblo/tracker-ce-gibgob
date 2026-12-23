package music.gibgob.link;

import android.app.PendingIntent;
import android.content.*;
import android.hardware.usb.*;
import android.media.*;
import android.os.Build;
import java.util.concurrent.atomic.AtomicBoolean;

// Only the Tracker Mini MIDI interface. Never claim audio, mass storage,
// change the configuration or reset the device.
final class Direct extends BroadcastReceiver {
    final Link a;
    final UsbManager usb;
    final String action;
    volatile UsbDeviceConnection conn;
    volatile UsbEndpoint out;
    int requestId;
    Direct(Link host){
        a=host;usb=a.getSystemService(UsbManager.class);
        action=a.getPackageName()+".USB";
        if(Build.VERSION.SDK_INT>=33)a.registerReceiver(this,new IntentFilter(action),Context.RECEIVER_NOT_EXPORTED);
        else a.registerReceiver(this,new IntentFilter(action));
    }
    UsbDevice mini(){
        if(usb!=null)for(UsbDevice d:usb.getDeviceList().values())
            if(d.getVendorId()==0x16d0&&d.getProductId()==0x1118)return d;
        return null;
    }
    UsbInterface midi(UsbDevice d){
        for(int i=0;i<d.getInterfaceCount();i++){
            UsbInterface f=d.getInterface(i);
            if(f.getInterfaceClass()==1&&f.getInterfaceSubclass()==3)return f;
        }
        return null;
    }
    String info(){
        boolean mic=false,play=false;
        for(AudioDeviceInfo d:a.getSystemService(AudioManager.class).getDevices(AudioManager.GET_DEVICES_ALL)){
            int t=d.getType();
            if(t==AudioDeviceInfo.TYPE_USB_DEVICE||t==AudioDeviceInfo.TYPE_USB_HEADSET||t==AudioDeviceInfo.TYPE_USB_ACCESSORY){
                mic|=d.isSource();play|=d.isSink();
            }
        }
        UsbDevice d=mini();
        StringBuilder report=new StringBuilder();
        if(usb==null)report.append("Android USB host unavailable");
        else{
            java.util.Map<String,UsbDevice> list=usb.getDeviceList();
            report.append("USB devices visible to Link: ").append(list.size());
            for(UsbDevice item:list.values()){
                report.append(String.format(java.util.Locale.US,"\n%04X:%04X",item.getVendorId(),item.getProductId()));
                boolean audio=false,storage=false;
                for(int i=0;i<item.getInterfaceCount();i++){
                    UsbInterface f=item.getInterface(i);
                    audio|=f.getInterfaceClass()==1&&f.getInterfaceSubclass()==2;
                    storage|=f.getInterfaceClass()==8;
                }
                if(item.equals(d))report.append(" Mini");
                if(audio)report.append(" Audio");
                if(midi(item)!=null)report.append(" MIDI");
                if(storage)report.append(" Storage");
            }
        }
        report.append("\nAndroid USB mic ").append(mic?"visible":"absent");
        if(d!=null&&midi(d)==null)report.append("\nFor controls select Link or Phone.");
        return report.toString();
    }
    void request(int gen){
        requestId=gen;
        UsbDevice d=mini();
        if(d==null||midi(d)==null){a.problem(gen,"Check data cable and leave Storage mode.");return;}
        if(usb.hasPermission(d)){start(gen,d);return;}
        a.status.setText("Allow USB access for the Mini.");
        usb.requestPermission(d,PendingIntent.getBroadcast(a,gen,new Intent(action).setPackage(a.getPackageName()),PendingIntent.FLAG_IMMUTABLE));
    }
    public void onReceive(Context c,Intent intent){
        if(!action.equals(intent.getAction())||requestId!=a.generation||!a.active)return;
        UsbDevice d=mini();
        if(d==null||!usb.hasPermission(d)){a.problem(requestId,"USB permission unavailable. Reconnect and allow access.");return;}
        start(requestId,d);
    }
    void start(int gen,UsbDevice d){
        a.status.setText("Checking direct MIDI…");
        a.began=android.os.SystemClock.elapsedRealtime();
        new Thread(()->{
            UsbDeviceConnection h=null;
            UsbInterface f=midi(d);
            boolean claimed=false;
            try{
                h=usb.openDevice(d);
                if(h==null||f==null||!(claimed=h.claimInterface(f,true))){
                    a.ui.post(()->a.problem(gen,"MIDI busy. Close other MIDI apps and reconnect."));return;
                }
                UsbEndpoint input=null,output=null;
                for(int i=0;i<f.getEndpointCount();i++){
                    UsbEndpoint e=f.getEndpoint(i);
                    if(e.getType()!=UsbConstants.USB_ENDPOINT_XFER_BULK)continue;
                    if(e.getDirection()==UsbConstants.USB_DIR_IN)input=e;else output=e;
                }
                if(input==null||output==null)throw new IllegalStateException();
                synchronized(this){if(a.generation!=gen)return;out=output;conn=h;}
                a.ui.post(()->{if(gen==a.generation)a.poll.run();});
                Wire wire=new Wire(msg->a.ui.post(()->{if(a.generation==gen)a.receive(msg);}));
                byte[] data=new byte[512];
                while(a.generation==gen){
                    int n=h.bulkTransfer(input,data,data.length,180);
                    for(int i=0;i+3<n;i+=4){
                        int cin=data[i]&255;
                        if(cin>=4&&cin<=7)wire.receive(data,i+1,cin==4?3:cin-4);
                    }
                    if(n<0)Thread.sleep(10);
                }
            }catch(Exception e){a.ui.post(()->a.problem(gen,"Direct USB stopped. Reconnect the Mini."));}
            finally{
                synchronized(this){if(conn==h)conn=null;}
                if(h!=null){if(claimed)h.releaseInterface(f);h.close();}
            }
        },"Mini MIDI").start();
    }
    synchronized boolean write(int gen,byte[] msg){
        if(gen!=a.generation||conn==null)return false;
        byte[] p=new byte[16];
        for(int i=0;i<4;i++){p[i*4]=(byte)(i==3?7:4);System.arraycopy(msg,i*3,p,i*4+1,3);}
        return conn.bulkTransfer(out,p,16,250)==16;
    }
}
