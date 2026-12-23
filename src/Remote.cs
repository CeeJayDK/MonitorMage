// Optional Windows .NET Framework 4.8 companion. No listener in the editor.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Security;
using System.Net.Sockets;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Threading;
using System.Windows.Forms;

static class Editor
{
	[StructLayout(LayoutKind.Sequential)]
	struct Packet { public IntPtr tag; public int size; public IntPtr data; }
	[DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out int pid);
	[DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr hwnd, uint message, IntPtr sender,
		ref Packet packet, uint flags, uint timeout, out IntPtr result);
	public static IntPtr Window;
	public static int Pid;
	public static bool Alive()
	{
		int pid;
		return GetWindowThreadProcessId(Window, out pid) != 0 && pid == Pid;
	}
	public static string Send(string command)
	{
		if (!Alive()) throw new IOException();
		string id = Guid.NewGuid().ToString("N");
		using (var map = MemoryMappedFile.CreateNew(@"Local\MonitorMageReply-" + id, 262144))
		using (var view = map.CreateViewStream())
		{
			string text = id + "\n" + command;
			var packet = new Packet { tag = new IntPtr(0x4d4d4301), size = text.Length * 2, data = Marshal.StringToHGlobalUni(text) };
			try
			{
				IntPtr ack;
				if (SendMessageTimeoutW(Window, 74, IntPtr.Zero, ref packet, 3, 5000, out ack) == IntPtr.Zero || ack == IntPtr.Zero)
					throw new IOException();
				using (var reader = new BinaryReader(view))
				{
					var answer = new StringBuilder();
					for (ushort c; (c = reader.ReadUInt16()) != 0;) answer.Append((char)c);
					return answer.ToString();
				}
			}
			finally { Marshal.FreeHGlobal(packet.data); }
		}
	}
}

sealed class Server : IDisposable
{
	readonly TcpListener listener;
	readonly X509Certificate2 certificate;
	readonly string host;
	readonly object gate = new object();
	readonly Semaphore slots = new Semaphore(6, 6);
	readonly HashSet<TcpClient> clients = new HashSet<TcpClient>();
	readonly DateTime expires = DateTime.UtcNow.AddMinutes(5);
	volatile bool stopped;
	volatile int attempts;
	volatile string session;
	public readonly string Code;
	public readonly string Fingerprint;
	public string Url { get { return "https://" + host + "/"; } }
	public string State
	{
		get
		{
			if (session != null) return "Paired. Stop to disconnect.";
			return attempts >= 5 || DateTime.UtcNow > expires ? "Code expired. Stop and start again." : "Pairing code   " + Code;
		}
	}
	public static bool Private(IPAddress ip)
	{
		var b = ip.GetAddressBytes();
		return b.Length == 4 && (b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168));
	}
	static byte[] RandomBytes(int count)
	{
		var bytes = new byte[count];
		using (var rng = RandomNumberGenerator.Create()) rng.GetBytes(bytes);
		return bytes;
	}
	static X509Certificate2 CreateCertificate(IPAddress address)
	{
		using (var rsa = new RSACng(2048))
		{
			var req = new CertificateRequest("CN=MonitorMage Remote", rsa, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
			var names = new SubjectAlternativeNameBuilder();
			names.AddIpAddress(address);
			req.CertificateExtensions.Add(names.Build());
			req.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(
				new OidCollection { new Oid("1.3.6.1.5.5.7.3.1") }, false));
			using (var temp = req.CreateSelfSigned(DateTimeOffset.UtcNow.AddMinutes(-5), DateTimeOffset.UtcNow.AddDays(7)))
			{
				var password = Convert.ToBase64String(RandomBytes(24));
				return new X509Certificate2(temp.Export(X509ContentType.Pfx, password), password);
			}
		}
	}
	public Server(IPAddress address)
	{
		if (!Private(address) && !address.Equals(IPAddress.Loopback)) throw new ArgumentException();
		Code = (BitConverter.ToUInt32(RandomBytes(4), 0) % 100000000).ToString("D8");
		certificate = CreateCertificate(address);
		using (var hash = SHA256.Create()) Fingerprint = BitConverter.ToString(hash.ComputeHash(certificate.RawData)).Replace("-", "");
		listener = new TcpListener(address, 0);
		listener.ExclusiveAddressUse = true;
		listener.Start(8);
		host = listener.LocalEndpoint.ToString();
		new Thread(Accept) { IsBackground = true }.Start();
	}
	public void Dispose()
	{
		stopped = true;
		listener.Stop();
		lock (clients) foreach (var client in clients) client.Close();
		certificate.Dispose();
	}
	void Accept()
	{
		while (!stopped)
		{
			try
			{
				var client = listener.AcceptTcpClient();
				var ip = ((IPEndPoint)client.Client.RemoteEndPoint).Address;
				if ((!Private(ip) && !ip.Equals(IPAddress.Loopback)) || !slots.WaitOne(0)) { client.Close(); continue; }
				lock (clients)
				{
					if (stopped) { client.Close(); return; }
					clients.Add(client);
				}
				ThreadPool.QueueUserWorkItem(delegate
				{
					try
					{
						client.ReceiveTimeout = client.SendTimeout = 4000;
						using (var tls = new SslStream(client.GetStream()))
						{
							tls.AuthenticateAsServer(certificate, false, SslProtocols.Tls12, false);
							Handle(tls);
						}
					}
					catch (Exception) { /* Closed, timed out or invalid connection. */ }
					finally
					{
						lock (clients) clients.Remove(client);
						client.Close();
						slots.Release();
					}
				});
			}
			catch (Exception) { if (!stopped) Thread.Sleep(100); }
		}
	}
	static void Reply(Stream stream, int status, string type, string body)
	{
		var bytes = Encoding.UTF8.GetBytes(body);
		var header = Encoding.ASCII.GetBytes("HTTP/1.1 " + status + (status == 200 ? " OK" : status == 400 ? " Bad Request" : " Forbidden") +
			"\r\nContent-Type: " + type + "; charset=utf-8\r\nContent-Length: " + bytes.Length +
			"\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n" +
			"Content-Security-Policy: default-src 'self'; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'\r\n\r\n");
		stream.Write(header, 0, header.Length);
		stream.Write(bytes, 0, bytes.Length);
	}
	static string Resource(string name)
	{
		using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
		using (var reader = new StreamReader(stream)) return reader.ReadToEnd();
	}
	static bool Allowed(string action)
	{
		switch (action)
		{
			case "status": case "look": case "profile": case "profile-auto": case "power": case "bypass":
			case "next-look": case "previous-look": case "set": return true;
			default: return false;
		}
	}
	void Handle(Stream stream)
	{
		var raw = new StringBuilder();
		while (raw.Length < 8192)
		{
			int c = stream.ReadByte();
			if (c < 0 || c > 127) return;
			raw.Append((char)c);
			if (c == 10 && raw.Length >= 4 && raw.ToString(raw.Length - 4, 4) == "\r\n\r\n") break;
		}
		Action badRequest = () => Reply(stream, 400, "application/json", "{}");
		if (raw.Length >= 8192) { badRequest(); return; }
		var lines = raw.ToString().Split(new[] { "\r\n" }, StringSplitOptions.RemoveEmptyEntries);
		if (lines.Length == 0) { badRequest(); return; }
		var headers = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
		for (int i = 1; i < lines.Length; ++i)
		{
			int colon = lines[i].IndexOf(':');
			if (colon <= 0) { badRequest(); return; }
			string key = lines[i].Substring(0, colon);
			if (key != key.Trim() || headers.ContainsKey(key)) { badRequest(); return; }
			headers.Add(key, lines[i].Substring(colon + 1).Trim());
		}
		string requestHost;
		if (!headers.TryGetValue("Host", out requestHost) || requestHost != host || headers.ContainsKey("Transfer-Encoding"))
		{ badRequest(); return; }
		if (lines[0] == "GET / HTTP/1.1") { Reply(stream, 200, "text/html", Resource("remote.html")); return; }
		if (lines[0] == "GET /remote.js HTTP/1.1") { Reply(stream, 200, "text/javascript", Resource("remote.js")); return; }
		const string json = "application/json";
		string origin, token;
		if (lines[0] != "POST /control HTTP/1.1" || !headers.TryGetValue("Origin", out origin) ||
			origin != "https://" + host || !headers.TryGetValue("X-MonitorMage", out token))
		{ Reply(stream, 403, json, "{}"); return; }
		int size;
		string length;
		if (!headers.TryGetValue("Content-Length", out length) ||
		    !int.TryParse(length, System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out size)
		    || size < 2 || size > 1024) { badRequest(); return; }
		var body = new byte[size];
		for (int offset = 0; offset < size;)
		{
			int read = stream.Read(body, offset, size - offset);
			if (read == 0) return;
			offset += read;
		}
		string command = new UTF8Encoding(false, true).GetString(body);
		var parts = command.Split('\n');
		if (parts.Length != 2 || command.IndexOfAny(new[] {'\0', '\r'}) >= 0) return;
		string answer = null;
		lock (gate)
		{
			if (stopped) return;
			if (parts[0] == "pair" && session == null && DateTime.UtcNow <= expires && attempts++ < 5 && parts[1] == Code)
			{
				session = Convert.ToBase64String(RandomBytes(32));
				answer = "{\"ok\":true,\"token\":\"" + session + "\"}";
			}
			else if (session != null && token == session && Allowed(parts[0]))
			{
				try { answer = Editor.Send(command); }
				catch (Exception) { answer = "{\"ok\":false,\"error\":\"MonitorMage is busy. Try again.\"}"; }
			}
		}
		Reply(stream, answer == null ? 403 : 200, json, answer ?? "{}");
	}
}
