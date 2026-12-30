using System;
using System.Linq;
using System.Collections.Generic;
class TestSetup {
    static void Expect(bool b) {if (!b) throw new Exception("Unexpected bridge state");}
    static void Main() {
        var history = new List<string>();
        Bridge.Mock = a => {
            string cmd = a.Last();
            history.Add(string.Join(" ",a));
            if(a[0]=="devices")return "List of devices attached\nphone device\nframe device\n127.0.0.1:5555 device\nbusy offline\npending unauthorized\n";
            Expect(a[0]=="-s");
            if(a[1]=="phone")return "Android";
            Expect(a[1]=="frame");
            if(cmd.StartsWith("test $(uname"))return "FRAME_OK\nSTATE=inactive\nEND";
            if(cmd.Contains("mktemp -d"))return "/home/steamos/.frame-uvc.abcdefgh12";
            if(cmd.StartsWith("sha256sum ")) {
                string name=cmd.Split('/').Last();
                return Payload.Files[name=="frame-uvc"?"sender":name]+"  file";
            }
            if(cmd.Contains("sudo -n"))throw new Exception("Needs sudo");
            return "OK";
        };
        string note;
        var devices=Bridge.Scan(out note);
        Expect(devices.Count==1 && devices[0]=="frame" && note.Length>0);
        Expect(!history.Any(c=>c.Contains(":5555")));
        foreach(string op in new[]{"install","status","stop","start","probe","remove"}) {
            var reply=Bridge.Operate("frame",op,"paper","1234:abcd","192.168.5.18","yuyv",true,op=="install",s=>{});
            Expect(history.Any(c=>c.Contains("manage.sh "+op+" paper 1234:abcd 192.168.5.18 yuyv yes")));
            Expect(history.Last().Contains("rmdir /home/steamos/.frame-uvc."));
            if(op=="install")Expect(reply.Contains("sudo bash ~/FrameUVC/usb-rule.sh 1234:abcd"));
        }
        Bridge.Operate("frame","install","cymple","auto","auto","auto",false,false,s=>{});
        Expect(history.Any(c=>c.Contains("manage.sh install cymple auto auto auto no")));
        int last=history.Count;
        try {Bridge.Operate("frame","install","both","auto","auto","auto",false,false,s=>{});}
        catch(Exception) {}
        Expect(last==history.Count);
        try {Bridge.Operate("frame","install","paper","1234:abcd","1.2.3.4","yuyv",true,false,s=>{});}
        catch(Exception) {}
        Expect(last==history.Count);
        Console.WriteLine("PASS: ADB selection, non-Frame rejection, commands, IP validation, permission fallback and cleanup");
    }
}
