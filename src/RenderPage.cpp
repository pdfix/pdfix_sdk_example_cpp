////////////////////////////////////////////////////////////////////////////////////////////////////
// RenderPage.cpp
// Copyright (c) 2018 Pdfix. All Rights Reserved.
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "pdfixsdksamples/RenderPage.h"

#include <iostream>
#include <memory>
#include <string>
#include "Pdfix.h"
#include "pdfixsdksamples/PdfixEngine.h"

using namespace PDFixSDK;

namespace RenderPage {

void Run(const std::wstring& open_path,  // source PDF document
         const std::wstring& password,   // open password
         const std::wstring& img_path,   // output image
         PdfImageParams img_params,      // output image params
         int page_num,                   // page number
         float zoom,                     // page zoom
         PdfRotate rotate,               // page rotation
         PdfDevRect clip_rect            // clip region
) {
  auto pdfix = PdfixEngine::Get();

  PdfDoc* doc = pdfix->OpenDoc(open_path.c_str(), password.c_str());
  if (!doc)
    throw PdfixException();

  // render first page to jpg image
  // the page, its view and the image are released on every path, also when an exception is thrown
  std::unique_ptr<PdfPage, void (*)(PdfPage*)> page(doc->AcquirePage(page_num),
                                                    [](PdfPage* p) { p->Release(); });
  if (!page)
    throw PdfixException();
  std::unique_ptr<PdfPageView, void (*)(PdfPageView*)> page_view(
      page->AcquirePageView(zoom, rotate), [](PdfPageView* v) { v->Release(); });
  if (!page_view)
    throw PdfixException();

  int width = page_view->GetDeviceWidth();
  int height = page_view->GetDeviceHeight();

  PdfRect clip_box;
  if (!(clip_rect.left == 0 && clip_rect.right == 0 && clip_rect.top == 0 &&
        clip_rect.bottom == 0)) {
    width = clip_rect.right - clip_rect.left;
    height = clip_rect.bottom - clip_rect.top;
    page_view->RectToPage(&clip_rect, &clip_box);
  }

  std::unique_ptr<PsImage, void (*)(PsImage*)> image(
      pdfix->CreateImage(width, height, kImageDIBFormatArgb), [](PsImage* i) { i->Destroy(); });
  if (!image)
    throw PdfixException();

  PdfPageRenderParams params;
  params.image = image.get();
  params.clip_box = clip_box;
  page_view->GetDeviceMatrix(&params.matrix);
  params.render_flags = kRenderAnnot | kRenderLCDText;  // | kRenderGrayscale;
  if (!page->DrawContent(&params))
    throw PdfixException();

  std::unique_ptr<PsStream, void (*)(PsStream*)> stream(
      pdfix->CreateFileStream(img_path.c_str(), kPsTruncate), [](PsStream* s) { s->Destroy(); });
  if (!stream)
    throw PdfixException();
  if (!image->SaveToStream(stream.get(), &img_params))
    throw PdfixException();
  stream.reset();

  // release the page before the document is closed
  image.reset();
  page_view.reset();
  page.reset();
  doc->Close();
}
}  // namespace RenderPage
