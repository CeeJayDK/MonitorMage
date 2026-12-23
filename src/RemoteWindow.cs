using System;
using System.Drawing;
using System.IO;
using System.Net;
using System.Net.NetworkInformation;
using System.Text;
using System.Windows.Forms;
using System.Collections.Generic;

// Fixed version 2-L byte-mode QR for the local HTTPS address only.
static class AddressCode
{
	static int Multiply(int a, int b)
	{
		int result = 0;
		while (b != 0)
		{
			if ((b & 1) != 0) result ^= a;
			a <<= 1;
			if (a >= 256) a ^= 0x11d;
			b >>= 1;
		}
		return result;
	}
	static int[] Encode(string url)
	{
		if (url.Length > 32) throw new ArgumentException();
		var bytes = new int[44];
		bytes[0] = 0x40 | (url.Length >> 4);
		bytes[1] = (url.Length & 15) << 4;
		int pos = 1;
		foreach (byte c in Encoding.ASCII.GetBytes(url))
		{
			bytes[pos++] |= c >> 4;
			bytes[pos] = (c & 15) << 4;
		}
		bool first = true;
		while (++pos < 34) { bytes[pos] = first ? 236 : 17; first = !first; }
		int[] poly = {1,216,194,159,111,199,94,95,113,157,193};
		var work = (int[])bytes.Clone();
		for (int i = 0; i < 34; ++i)
		{
			int k = work[i];
			for (int j = 0; j < poly.Length; ++j) work[i+j] ^= Multiply(k, poly[j]);
		}
		Array.Copy(work, 34, bytes, 34, 10);
		return bytes;
	}
	public static Bitmap Draw(string address)
	{
		var data = Encode(address);
		var m = new bool?[25,25];
		for (int i = 0; i < 25; ++i) m[6,i] = m[i,6] = i%2 == 0;
		foreach (var p in new[] {new Point(3,3), new Point(21,3), new Point(3,21), new Point(18,18)})
		{
			int r = p.X == 18 ? 2 : 4;
			for (int x = -r; x <= r; ++x)
			for (int y = -r; y <= r; ++y)
			{
				int a = p.X+x, b = p.Y+y, d = Math.Max(Math.Abs(x),Math.Abs(y));
				if (a>=0 && a<25 && b>=0 && b<25) m[a,b] = r==2 ? d!=1 : d!=2 && d!=4;
			}
		}
		for (int i=0;i<15;++i)
		{
			bool v = ((0x77c4 >> i)&1)!=0;
			if(i<8) m[8,i<6?i:i+1]=v; else m[i==8?7:14-i,8]=v;
			if(i<8) m[24-i,8]=v; else m[8,10+i]=v;
		}
		m[8,17]=true;
		int bit=0;
		bool up=true;
		for(int col=24;col>0;col-=2)
		{
			if(col==6) --col;
			for(int row=0;row<25;++row)
			for(int i=0;i<2;++i)
			{
				int x=col-i,y=up?24-row:row;
				if(m[x,y].HasValue) continue;
				bool v=bit<352 && ((data[bit/8]>>(7-bit%8))&1)!=0;
				m[x,y]=v^((x+y)%2==0);
				++bit;
			}
			up=!up;
		}
		var image=new Bitmap(198,198);
		using(var g=Graphics.FromImage(image))
		{
			g.Clear(Color.White);
			for(int x=0;x<25;++x)
			for(int y=0;y<25;++y)
				if(m[x,y]==true) g.FillRectangle(Brushes.Black,24+6*x,24+6*y,6,6);
		}
		return image;
	}
}

sealed class RemoteWindow : Form
{
	readonly ComboBox networks = new ComboBox();
	readonly Button toggle = new Button();
	readonly PictureBox image = new PictureBox();
	readonly Label status = new Label(), address = new Label(), fingerprint = new Label();
	readonly Timer watch = new Timer();
	Server server;
	void Add(Control c, string text, int x, int y, int w, int h)
	{
		c.Text=text;
		c.SetBounds(x,y,w,h);
		Controls.Add(c);
	}
	RemoteWindow()
	{
		Text="MonitorMage Remote";
		Font=new Font("Segoe UI",10);
		AutoScaleMode=AutoScaleMode.Dpi;
		AutoScaleDimensions=new SizeF(96,96);
		BackColor=Color.FromArgb(35,39,46);
		ForeColor=Color.WhiteSmoke;
		ClientSize=new Size(508,416);
		FormBorderStyle=FormBorderStyle.FixedSingle;
		MaximizeBox=false;
		StartPosition=FormStartPosition.CenterScreen;
		Add(new Label(),"Choose the address on your trusted home network.",20,18,470,28);
		networks.DropDownStyle=ComboBoxStyle.DropDownList;
		foreach(var adapter in NetworkInterface.GetAllNetworkInterfaces())
			if (adapter.OperationalStatus==OperationalStatus.Up)
				foreach(var a in adapter.GetIPProperties().UnicastAddresses)
					if(Server.Private(a.Address)) networks.Items.Add(a.Address);
		Add(networks,"",20,50,253,32);
		if(networks.Items.Count>0) networks.SelectedIndex=0;
		Add(toggle,"Start pairing",290,45,196,37);
		toggle.BackColor=Color.FromArgb(61,74,89);
		toggle.Enabled=networks.Items.Count>0;
		toggle.Click+=delegate { if(server==null) Start(); else Stop(); };
		Add(image,"",20,101,198,198);
		Add(address,"",234,102,260,50);
		Add(status,toggle.Enabled?"Remote is off.":"No private IPv4 address found.",234,154,260,56);
		status.ForeColor=Color.LightSkyBlue;
		Add(new Label(),"Scan the address on your phone. Verify the certificate fingerprint below before entering the code.",234,212,261,100);
		Add(fingerprint,"Closing this window stops the remote and forgets the paired device.",20,319,470,91);
		watch.Interval=500;
		watch.Tick+=delegate {
			if(!Editor.Alive()) Close();
			else if(server!=null) status.Text=server.State;
		};
		watch.Start();
		FormClosed+=delegate { watch.Stop(); Stop(); };
	}
	void Stop()
	{
		if(server!=null) server.Dispose();
		server=null;
		if(image.Image!=null) image.Image.Dispose();
		image.Image=null;
		networks.Enabled=true;
		toggle.Text="Start pairing";
		status.Text="Remote is off.";
		address.Text=fingerprint.Text="";
	}
	void Start()
	{
		try
		{
			server=new Server((IPAddress)networks.SelectedItem);
			networks.Enabled=false;
			toggle.Text="Stop and disconnect";
			image.Image=AddressCode.Draw(server.Url);
			address.Text=server.Url;
			status.Text=server.State;
			fingerprint.Text="Certificate SHA-256   ·   One device per session\r\n"+
				server.Fingerprint.Substring(0,32)+"\r\n"+server.Fingerprint.Substring(32);
		}
		catch(Exception ex)
		{
			Stop();
			MessageBox.Show(this,ex.Message,"Could not start Remote");
		}
	}
	[STAThread]
	static int Main(string[] args)
	{
		long handle;
		if(args.Length!=2 || !int.TryParse(args[0],out Editor.Pid) || !long.TryParse(args[1],out handle)) return 1;
		Editor.Window=new IntPtr(handle);
		if(!Editor.Alive()) return 1;
		Application.EnableVisualStyles();
		Application.Run(new RemoteWindow());
		return 0;
	}
}
