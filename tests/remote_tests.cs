using System;
using System.Net;
using System.Net.Sockets;
using System.Net.Security;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Threading;
using System.Runtime.InteropServices;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Drawing;

class RemoteTests
{
	[DllImport("user32.dll")] static extern IntPtr FindWindowW([MarshalAs(UnmanagedType.LPWStr)]string cls, IntPtr title);
	[DllImport("user32.dll")] static extern bool PostMessageW(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);
	static void Check(bool success, string why)
	{
		if(!success) throw new Exception(why);
	}
	static string Run(string args, int expected)
	{
		var info = new ProcessStartInfo("MonitorMage.exe","--self-test-control-client "+args);
		info.UseShellExecute=false;
		info.RedirectStandardOutput=true;
		using(var process = Process.Start(info))
		{
			string text=process.StandardOutput.ReadToEnd();
			Check(process.WaitForExit(9000) && process.ExitCode==expected,args+" failed: "+text);
			return text;
		}
	}
	static string Send(Server server,string command,string token, bool allowed, bool wrongOrigin=false, string malformed=null)
	{
		var uri=new Uri(server.Url);
		using(var tcp=new TcpClient("127.0.0.1",uri.Port))
		using(var ssl=new SslStream(tcp.GetStream(),false,(s,c,ch,e)=>
			BitConverter.ToString(SHA256.Create().ComputeHash(c.GetRawCertData())).Replace("-","")==server.Fingerprint))
		{
			ssl.AuthenticateAsClient("127.0.0.1",null,SslProtocols.Tls12,false);
			string request=(command==null?"GET /":"POST /control")+" HTTP/1.1\r\nHost: "+uri.Authority+"\r\n";
			if(command!=null)
				request+="Origin: https://"+(wrongOrigin?"example.invalid":uri.Authority)+"\r\nX-MonitorMage: "+token+
					"\r\nContent-Length: "+Encoding.UTF8.GetByteCount(command)+"\r\n";
			if(malformed=="host") request=request.Replace("Host: "+uri.Authority+"\r\n","");
			if(malformed=="duplicate") request+="hOsT: "+uri.Authority+"\r\n";
			if(malformed=="length") request=request.Substring(0,request.IndexOf("Content-Length:"));
			var bytes=Encoding.UTF8.GetBytes(request+"\r\n"+(malformed==null?command:""));
			ssl.Write(bytes);
			using(var reader=new StreamReader(ssl))
			{
				string result=reader.ReadToEnd();
				Check(result.StartsWith(malformed!=null?"HTTP/1.1 400":allowed?"HTTP/1.1 200":"HTTP/1.1 403"),"Unexpected HTTP response");
				return result.Substring(result.IndexOf("\r\n\r\n")+4);
			}
		}
	}
	[DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr handle,out int pid);
	[DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
	static int Main()
	{
		if(FindWindowW("MonitorMageControlTest",IntPtr.Zero)!=IntPtr.Zero) return 2;
		Check(Run("--status",0).Contains("\"running\":false"),"Cold status");
		Check(Run("--look A",0).Contains("\"look\":\"A\""),"Cold launch");
		Editor.Window=FindWindowW("MonitorMageControlTest",IntPtr.Zero);
		int hostId;
		GetWindowThreadProcessId(Editor.Window,out hostId);
		using(var host=Process.GetProcessById(hostId))
		try
		{
			Editor.Pid=host.Id;
			for(int i=0;i<200;++i)
			{
				Editor.Window=FindWindowW("MonitorMageControlTest",IntPtr.Zero);
				if(Editor.Alive()) break;
				Thread.Sleep(35);
			}
			Check(Editor.Alive() && !IsWindowVisible(Editor.Window),"Test instance failed to start quietly");
			Check(Run("--status",0).Contains("\"look\":\"A\""),"Startup");
			Run("--pin-look",0);
			Check(Run("--next-look",0).Contains("\"look\":\"B\""),"Next look");
			Run("--pin-look",0);
			Check(Run("--next-favorite",0).Contains("\"look\":\"A\""),"Wrap");
			Run("--set contrast -50",0);
			Run("--set pivot 70",0);
			Run("--set shadows -25",0);
			Run("--set highlights 25",0);
			var curve=Run("--set contrast 50",0);
			Check(curve.Contains("\"pivot\":70") && curve.Contains("\"shadows\":-25") &&
			      curve.Contains("\"highlights\":25"),"Independent contrast modifiers");
			Run("--set contrast 51",2);
			Run("--set pivot 19",2);
			Run("--set contrast 17",0);
			Run("--previous-favorite",0);
			Check(Run("--look A",0).Contains("\"contrast\":17"),"Draft");
			Check(Run("--profile TrayGame",0).Contains("\"look\":\"B\""),"Manual profile");
			Check(Run("--profile Desktop",0).Contains("\"look\":\"A\""),"Desktop");
			Check(Run("--profile-auto",0).Contains("\"pinned\":false"),"Automatic");
			Check(Run("--power on",0).Contains("\"power\":true"),"Power");
			Run("--set warmth -51",2);
			Run("--set saturation 301",2);
			Run("--look Missing",2);
			Run("--unpin-look",0);
			using(var server=new Server(IPAddress.Loopback))
			{
				foreach(var field in new[]{"host","duplicate","length"})
					Send(server,"status","pair",false,false,field);
				Check(Send(server,null,null,true).Contains("Pair this device"),"Page");
				Send(server,"power\noff","bad",false);
				Send(server,"pair\nwrong","pair",false);
				string response=Send(server,"pair\n"+server.Code,"pair",true);
				string token=response.Split('"')[5];
				Send(server,"pair\n"+server.Code,"pair",false);
				Send(server,"power\noff",token,false,true);
				Send(server,"screenshot\n",token,false);
				Check(Send(server,"status\n",token,true).Contains("\"power\":true"),"Unauthorized change");
				Check(Send(server,"set\nsaturation 119",token,true).Contains("\"saturation\":119"),"Slider");
				Check(Send(server,"bypass\non",token,true).Contains("\"bypass\":true"),"Bypass");
				Check(Run("--status",0).Contains("\"bypass\":true"),"CLI sync");
			}
			using(var server=new Server(IPAddress.Loopback))
			{
				for(int i=0;i<5;++i) Send(server,"pair\nwrong","pair",false);
				Send(server,"pair\n"+server.Code,"pair",false);
			}
			using(var qr=AddressCode.Draw("https://192.168.10.1:12345/")) Check(qr.Width==198,"QR size");
			Console.WriteLine("CLI, isolated editor, HTTPS, pairing and remote changes passed.");
			return 0;
		}
		catch(Exception ex) { Console.Error.WriteLine(ex); return 1; }
		finally
		{
			if(Editor.Alive()) PostMessageW(Editor.Window,16,IntPtr.Zero,IntPtr.Zero);
			if(!host.WaitForExit(3000)) Console.Error.WriteLine("Waiting for fixture timeout.");
		}
	}
}
