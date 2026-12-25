#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <mutex>

namespace screenshot
{
// The worker borrows the device exclusively. An intervening display change
// invalidates the loan even if the notification arrives before capture ends.
class DeviceCache
{
public:
	struct Entry
	{
		Microsoft::WRL::ComPtr<ID3D11Device> device;
		LUID adapter {};
		HMONITOR monitor = nullptr;
		bool hdr = false;
		ULONGLONG generation = 0;
	};

	~DeviceCache();
	Entry Take();
	void Return(Entry entry);
	void Invalidate();
#ifdef MONITORMAGE_SIMULATE_EMPTY_FRAME
	bool HasDevice();
#endif

private:
	static void CALLBACK Expire(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER);
	std::mutex _mutex;
	Entry _idle;
	ULONGLONG _generation = 0;
	ULONGLONG _deadline = 0;
	PTP_TIMER _timer = nullptr;
};
}
