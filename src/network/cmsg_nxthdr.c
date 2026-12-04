#include <sys/socket.h>

struct cmsghdr *__cmsg_nxthdr(struct msghdr *mhdr, struct cmsghdr *cmsg)
{
	if (!mhdr || !cmsg || !mhdr->msg_control ||
	    mhdr->msg_controllen < sizeof(struct cmsghdr))
		return 0;
	if ((unsigned char *)cmsg < (unsigned char *)mhdr->msg_control ||
	    (unsigned char *)cmsg >= __MHDR_END(mhdr))
		return 0;
	return CMSG_NXTHDR(mhdr, cmsg);
}
